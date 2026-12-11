#ifndef SCHEME_PRO_FRAME_H
#define SCHEME_PRO_FRAME_H

#include"Datum.h"

#include<memory>
#include<string>
#include<unordered_map>
#include<vector>

namespace Frame{
    //编译期环境：分析阶段给每个名字分配一个词法地址(depth,index)
    //depth表示要往外走几层，index表示在本层是第几个槽位；
    //运行时Env按同样的顺序存值，两边对齐了才能直接按下标取到东西
    struct CompileEnv{
        CompileEnv* parent;
        std::vector<std::string> local_vars;
        std::unordered_map<std::string,std::string> introduced_aliases;

        CompileEnv();
        CompileEnv(CompileEnv*,const std::vector<std::string>&);
        std::pair<int,int> resolve(const std::string&) const;
        std::pair<int,int> add(const std::string&);
        void remove_last();
        bool is_global() const;
        void add_alias(const std::string&,const std::string&);
    };

    //运行时环境：一帧存若干槽位，再用一个指针指向外层环境
    //闭包捕获的就是这个shared_ptr，所以过程返回以后，它定义时的环境还活着
    //绝大多数调用帧只有两三个参数，前inline_capacity个槽位直接放在对象里，
    //多出来的才另外分配vector，这样普通调用就少一次堆分配
    struct Env:std::enable_shared_from_this<Env>{
        static const size_t inline_capacity=4;

        std::shared_ptr<Env> parent_;
        Datum_Utility::Datum inline_values_[inline_capacity];
        std::vector<Datum_Utility::Datum> extra_values_;
        size_t size_=0;

        explicit Env(std::shared_ptr<Env> ={});
        Datum_Utility::Datum get(int depth,int index) const;
        void set(int depth,int index,Datum_Utility::Datum);
        void add(Datum_Utility::Datum);
        [[nodiscard]]std::size_t size() const{return (size_);}
    };
}

#endif
