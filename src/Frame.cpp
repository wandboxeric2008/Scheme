#include"Frame.h"
#include"Exception.h"

#include<algorithm>
#include<stdexcept>

namespace Frame{
    namespace{
        //从当前环境一路走到最外层，数一下一共有几层
        //解析别名的时候要用它，因为别名表挂在全局环境上
        int depth_to_root(const CompileEnv* environment){
            int depth=0;
            while(environment->parent){
                environment=environment->parent;
                ++depth;
            }
            return (depth);
        }
    }

    CompileEnv::CompileEnv():parent(nullptr){}

    CompileEnv::CompileEnv(CompileEnv* parent,const std::vector<std::string>& local)
        :parent(parent),local_vars(local){}

    //解析名字，返回词法地址(depth,index)
    //先在本层找，找不到再逐层往外找；都没有就返回(-1,-1)，由调用者报错。
    //遮蔽就是靠这个顺序实现的：内层先命中，外层同名绑定自然被挡住。
    //局部环境里找不到时还要看一次全局的alias表：宏展开引入的内部名字
    //会登记一条"内部名->原名"的映射，这样它仍然能解析到定义处的全局绑定。
    //alias只在全局查，而且排在局部之后，所以宏引入的tmp#3不会盖掉用户自己的tmp
    std::pair<int,int> CompileEnv::resolve(const std::string& name) const{
        int depth=0;
        const CompileEnv* environment=this;
        while(environment){
            const auto found=std::find(environment->local_vars.begin(),environment->local_vars.end(),name);
            if(found!=environment->local_vars.end()){
                return {depth,(int)(found-environment->local_vars.begin())};
            }
            environment=environment->parent;
            ++depth;
        }

        const int root_depth=depth_to_root(this);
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

    //在当前帧末尾追加一个名字，返回它在本层的槽位号
    //运行时Env::add也是往末尾追加，两边顺序一致，下标才对得上。
    //重名检查不在这里做：lambda参数是Analyzer查的，顶层define也用Analyzer的全局表查，
    //这里只管分配位置，保证"第几个add"就是"第几个槽位"
    std::pair<int,int> CompileEnv::add(const std::string& name){
        const int index=(int)local_vars.size();
        local_vars.push_back(name);
        return {0,index};
    }

    //撤销上一次add，用在define分析失败的时候
    //名字先占位再分析初始化式，分析失败必须把占位删掉，
    //否则后面的顶层定义会拿到错位的槽位号
    void CompileEnv::remove_last(){
        if(local_vars.empty()){
            throw std::logic_error("Cannot remove an empty compile-time frame");
        }
        local_vars.pop_back();
    }

    //判断是不是全局环境，只有全局环境才允许define
    bool CompileEnv::is_global() const{
        return (parent==nullptr);
    }

    //登记一条定义处的别名，写在全局环境上
    //resolve查不到局部绑定时会用这张表
    void CompileEnv::add_alias(const std::string& introduced,const std::string& original){
        CompileEnv* root=this;
        while(root->parent){
            root=root->parent;
        }
        root->introduced_aliases.insert_or_assign(introduced,original);
    }

    Env::Env(std::shared_ptr<Env> enclosing):parent_(std::move(enclosing)){}

    //按词法地址取值：先按depth往外走，再按index取本层第几个
    //越界说明运行时环境跟分析阶段对不上（比如某个define求值时抛了异常、
    //后面的槽位整体错位），直接报错，不能返回一个随便的值，
    //否则错误会被藏到后面很远的地方，调试时根本查不出来。
    //前inline_capacity个槽位在对象内部，多出来的在extra_values_里，
    //两边用同一个下标分段，顺序和add的顺序完全一致
    Datum_Utility::Datum Env::get(int depth,int index) const{
        const Env* environment=this;
        while(depth>0){
            if(!environment->parent_){
                throw SchemeException::Evaluator_Error("unbound variable: the lexical environment is too shallow");
            }
            environment=environment->parent_.get();
            --depth;
        }
        if(index<0||(size_t)index>=environment->size_){
            throw SchemeException::Evaluator_Error("unbound variable: no such slot");
        }
        if((size_t)index<inline_capacity){
            return (environment->inline_values_[index]);
        }
        return (environment->extra_values_[(size_t)index-inline_capacity]);
    }

    //按词法地址写入：路程和取值一样，只是最后是赋值。
    //set!和define都会走到这里：define只写全局帧的第index个槽位，
    //set!则可能写当前帧，也可能按depth写到外层帧（闭包里改外层变量）
    void Env::set(int depth,int index,Datum_Utility::Datum value){
        Env* environment=this;
        while(depth>0){
            if(!environment->parent_){
                throw SchemeException::Evaluator_Error("set!: the lexical environment is too shallow");
            }
            environment=environment->parent_.get();
            --depth;
        }
        if(index<0||(size_t)index>=environment->size_){
            throw SchemeException::Evaluator_Error("set!: no such binding");
        }
        if((size_t)index<inline_capacity){
            environment->inline_values_[index]=std::move(value);
        }
        else{
            environment->extra_values_[(size_t)index-inline_capacity]=std::move(value);
        }
    }

    //在当前帧末尾追加一个绑定，位置必须和CompileEnv::add分配的一致。
    //先填内嵌的4个槽位，填满以后才往extra_values_里放，
    //这样普通的两三个参数的调用帧完全不需要堆分配
    void Env::add(Datum_Utility::Datum value){
        if(size_<inline_capacity){
            inline_values_[size_]=std::move(value);
        }
        else{
            extra_values_.push_back(std::move(value));
        }
        ++size_;
    }
}
