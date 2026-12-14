#include"Frame.h"
#include"Exception.h"
#include<algorithm>
#include<stdexcept>

namespace Frame{
    namespace{
        //返回作用域的depth
        int depth_to_root(const CompileEnv* environment){
            int depth=0;
            while(environment->parent!=nullptr){
                environment=environment->parent,depth++;
            }
            return depth;
        }
    }
    CompileEnv::CompileEnv():parent(nullptr){}
    CompileEnv::CompileEnv(CompileEnv* parent,const std::vector<std::string>& local):parent(parent),local_vars(local){}
    //解析变量名，返回词法地址(depth,index)。无法找到则返回{-1,-1}，不会自动报错
    std::pair<int,int> CompileEnv::resolve(const std::string& name) const{
        //先在本层找，找不到再逐层往外找，找完全局后再调用全局的宏改写映射用原始名找，都没有就返回(-1,-1)，由调用者报错
        //这样不仅实现了遮蔽，还保证了宏变量不会影响用户自定义的变量
        int depth=0;
        const CompileEnv* environment=this;
        while(environment){
            //find返回指向该元素的迭代器，找不到则返回end
            const auto found=std::find(environment->local_vars.begin(),environment->local_vars.end(),name);
            if(found!=environment->local_vars.end()){
                return {depth,(int)(found-environment->local_vars.begin())};
            }
            environment=environment->parent;
            depth++;
        }
        const int root_depth=depth_to_root(this);
        //刚才已经循环到nullptr废了，只能再次循环向外走到全局那一层
        const CompileEnv* root=this;
        while(root->parent){
            root=root->parent;
        }
        const auto alias=root->introduced_aliases.find(name);
        if(alias!=root->introduced_aliases.end()){
            const auto found=std::find(root->local_vars.begin(),root->local_vars.end(),alias->second);
            if(found!=root->local_vars.end()){
                return {root_depth,(int)(found-root->local_vars.begin())};
            }
        }
        return {-1,-1};
    }
    //在当前帧追加变量名name，返回它相对于本层的词法地址(0,index)
    //只管分配位置，检查重名交给Analyzer
    std::pair<int,int> CompileEnv::add(const std::string& name){
        const int index=(int)local_vars.size();
        local_vars.push_back(name);
        return {0,index};
    }
    //撤销上一次的add（用于define失败之时）
    //非法则报错
    void CompileEnv::remove_last(){
    //之所以需要先add后删，是因为define的过程需要作用于已add过的变量名
        if(local_vars.empty()){
        //一般都是先add后删，这只是一个防御性检查
            throw std::logic_error("Cannot remove an empty compile-time frame");
        }
        local_vars.pop_back();
        return;
    }
    //判断是不是全局环境
    bool CompileEnv::is_global() const{
        return parent==nullptr;
    }
    //登记一条<别名key,原始名value>，写在全局环境上
    void CompileEnv::add_alias(const std::string& introduced,const std::string& original){
        CompileEnv* root=this;
        //循环往外走到全局那层
        while(root->parent){
            root=root->parent;
        }
        root->introduced_aliases.insert_or_assign(introduced,original);
        return;
    }
    //Env的构造函数，根据闭包创建帧
    Env::Env(std::shared_ptr<Env> enclosing):parent_(std::move(enclosing)){}
    //按词法地址返回token封装
    Datum_Utility::Datum Env::get(int depth,int index) const{
        //先走到对应层，再走到对应index
        //过程中，越界则报错退出
        //注意：别忘了判断该变量值存于预留槽还是额外槽
        const Env* environment=this;
        while(depth>0){
            if(!environment->parent_){
                throw SchemeException::Evaluator_Error("unbound variable: the lexical environment is too shallow");
            }
            environment=environment->parent_.get();
            depth--;
        }
        if(index<0||(size_t)index>=environment->size_){
            throw SchemeException::Evaluator_Error("unbound variable: no such slot");
        }
        const auto& value=(size_t)index<inline_capacity?environment->inline_values_[index]:environment->extra_values_[(size_t)index-inline_capacity];
        if(!value.base){
            throw SchemeException::Evaluator_Error("unbound variable: failed definition");
        }
        return value;
    }
    //存入词法地址和变量值（相对于本层的depth）
    void Env::set(int depth,int index,Datum_Utility::Datum value){
        Env* environment=this;
        //先检查depth是否越界（只有太大会越界）
        while(depth>0){
            if(!environment->parent_){
                throw SchemeException::Evaluator_Error("set!: the lexical environment is too shallow");
            }
            environment=environment->parent_.get();
            depth--;
        }
        //检查越界
        if(index<0||(size_t)index>=environment->size_){
            throw SchemeException::Evaluator_Error("set!: no such binding");
        }
        auto& slot=(size_t)index<inline_capacity?environment->inline_values_[index]:environment->extra_values_[(size_t)index-inline_capacity];
        if(!slot.base){
            throw SchemeException::Evaluator_Error("set!: failed definition");
        }
        slot=std::move(value);
        return;
    }
    void Env::recover_global_names(CompileEnv& names) const{
        // begin 中尚未执行的 define 只有编译期名字，没有运行时槽位。
        while(names.local_vars.size()>size_){
            names.remove_last();
        }
        // 初始化本身失败时，槽位已分配。只取消名字，不复用可能被闭包捕获的地址。
        // 合法 Void 的 base 非空，因此不会误删正常返回 Void 的定义。
        if(size_ && names.local_vars.size()==size_){
            const auto& last=size_<=inline_capacity?inline_values_[size_-1]:extra_values_.back();
            if(!last.base){
                names.local_vars.back().clear();
            }
        }
    }
    //在当前帧追加一个变量需要绑定的值
    void Env::add(Datum_Utility::Datum value){
        if(size_<inline_capacity){
            inline_values_[size_]=std::move(value);
        }
        else{
            extra_values_.push_back(std::move(value));
        }
        size_++;
        return;
    }
}