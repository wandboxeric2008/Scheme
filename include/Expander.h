#ifndef SCHEME_PRO_EXPANDER_H
#define SCHEME_PRO_EXPANDER_H

#include"Datum.h"
#include"Frame.h"
#include<memory>
#include<optional>

namespace Expander{
    //宏改写器
    //内部状态（宏表、别名表、计数器）藏在Impl里，跨多次顶层展开一直保留
    class Expander{
        struct Impl;//宏改写的工具库，定义在Expander.cpp里
        std::unique_ptr<Impl> impl_;//指向自己独有的Impl，每个Expander会独占一个自己的Impl
        public:
            Expander();
            ~Expander();

            //只允许移动构造、移动赋值，因为是unique_ptr
            
            Expander(Expander&&) noexcept;
            Expander& operator=(Expander&&) noexcept;
            Expander(const Expander&)=delete;
            Expander& operator=(const Expander&)=delete;
            std::optional<Datum_Utility::Datum> expand_top_level(const Datum_Utility::Datum&);
            void register_aliases(Frame::CompileEnv&) const;
    };
}

#endif