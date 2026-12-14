#ifndef SCHEME_PRO_FRAME_H
#define SCHEME_PRO_FRAME_H

#include"Datum.h"
#include<memory>
#include<string>
#include<unordered_map>
#include<vector>

namespace Frame{
    //- CompileEnv：分析阶段使用，记录变量名及其词法地址
    //- Env：运行阶段使用，按照词法地址保存和读取变量的实际值
    //- 词法地址(depth,index)：depth表示要往外走几层，index表示在本层是第几个槽位
    //- 变量的值也被存进对应的词法地址，这样evaluate时通过词法地址就可以快速取出变量名或值

    //一个作用域
    struct CompileEnv{
        CompileEnv* parent;//邻外层的作用域（普通指针）
        std::vector<std::string> local_vars;//本层变量，vector的好处是有序且允许精准访问
        std::unordered_map<std::string,std::string> introduced_aliases;//宏改写的映射，<key别名,value原始名>
        //别名都被记录为全局变量
        //evaluate时先从在局部向外一层层查找原名变量，均没有才使用别名在全局变量中直接查找

        CompileEnv();
        CompileEnv(CompileEnv*,const std::vector<std::string>&);
        std::pair<int,int> resolve(const std::string&) const;
        std::pair<int,int> add(const std::string&);
        void remove_last();
        bool is_global() const;
        void add_alias(const std::string&,const std::string&);
    };
    //一个运行帧
    struct Env:std::enable_shared_from_this<Env>{
    //std::enable_shared_from_this<Env>的作用是允许一个由shared_ptr管理的对象通过成员函数获得指向自己的shared_ptr
    //因为Env可能需要把自身shared_ptr交给闭包或其他对象保存，这样即使自身销毁，shared_ptr也不会delete，保证环境还活着

        //预留的词法地址槽位数
        static const size_t inline_capacity=4;//大多数帧只有两三个参数，因此预留4个词法地址槽位
        std::shared_ptr<Env> parent_;//上一层
        Datum_Utility::Datum inline_values_[inline_capacity];//预留的词法地址槽位
        std::vector<Datum_Utility::Datum> extra_values_;//超出预期的词法地址槽位
        size_t size_=0;//变量数量
        explicit Env(std::shared_ptr<Env> ={});
        Datum_Utility::Datum get(int depth,int index) const;
        void set(int depth,int index,Datum_Utility::Datum);
        void add(Datum_Utility::Datum);
        void recover_global_names(CompileEnv&) const;

        //返回变量数量
        [[nodiscard]]std::size_t size() const{
            return size_;
        }
    };
}

#endif