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

    //运行时环境：一帧就是一个vector，再用一个指针指向外层环境
    //闭包捕获的就是这个shared_ptr，所以过程返回以后，它定义时的环境还活着
    struct Env:std::enable_shared_from_this<Env>{
        std::shared_ptr<Env> parent_;
        std::vector<Datum_Utility::Datum> values_;

        explicit Env(std::shared_ptr<Env> ={});
        Datum_Utility::Datum get(int depth,int index) const;
        void set(int depth,int index,Datum_Utility::Datum);
        void add(Datum_Utility::Datum);
        [[nodiscard]]std::size_t size() const{return (values_.size());}
    };
}

#endif
