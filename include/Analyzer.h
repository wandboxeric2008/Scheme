#ifndef SCHEME_PRO_ANALYZER_H
#define SCHEME_PRO_ANALYZER_H

#include"Datum.h"
#include"Evaluator.h"
#include"Frame.h"
#include<memory>

namespace AST{
    //所有AST节点的基类
    //eval是求值的唯一入口，tail_position表示当前表达式是是否为尾位置
    class ASTNodeBase{
        public:
            virtual ~ASTNodeBase()=default;
            virtual Evaluator::EvalResult eval(Frame::Env&,bool tail_position) const =0;
    };
    //AST节点的封装
    class ASTNode{
        public:
            std::shared_ptr<ASTNodeBase> root;//指向该AST节点
            ASTNode(ASTNodeBase*);
            explicit ASTNode(std::shared_ptr<ASTNodeBase>);
            ASTNodeBase* operator->() const;
            ASTNodeBase& operator*() const;
            [[nodiscard]]ASTNodeBase* get() const;
    };
}
namespace Analyzer{
    AST::ASTNode analyze(const Datum_Utility::Datum&,Frame::CompileEnv&);
}

#endif