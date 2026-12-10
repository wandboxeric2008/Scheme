#ifndef SCHEME_PRO_EXPANDER_H
#define SCHEME_PRO_EXPANDER_H

#include"Datum.h"
#include"Frame.h"

#include<memory>
#include<optional>

namespace Expander{
    //展开器：把派生形式和宏调用改写成核心语法
    //内部状态（宏表、别名表、计数器）藏在Impl里，跨多次顶层展开一直保留
    class Expander{
        //私有实现，定义在Expander.cpp里；具体表示属于实现细节
        struct Impl;
        std::unique_ptr<Impl> impl_;
        public:
            Expander();
            ~Expander();
            Expander(Expander&&) noexcept;
            Expander& operator=(Expander&&) noexcept;
            Expander(const Expander&) = delete;
            Expander& operator=(const Expander&) = delete;

            //展开一个顶层datum；如果它只是define-syntax，返回nullopt表示不产生表达式
            std::optional<Datum_Utility::Datum> expand_top_level(const Datum_Utility::Datum&);
            //把展开过程中攒下的定义处别名登记给Analyzer
            void register_aliases(Frame::CompileEnv&) const;
    };
}

#endif
