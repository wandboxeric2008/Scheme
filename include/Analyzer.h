#ifndef SCHEME_PRO_ANALYZER_H
#define SCHEME_PRO_ANALYZER_H

#include"Datum.h"
#include"Evaluator.h"
#include"Frame.h"

#include<memory>

namespace AST{
    //所有AST节点的基类
    //eval是求值的唯一入口，tail_position表示当前表达式是不是在尾位置，
    //尾位置上的调用会返回TailCall而不是直接调用
    class ASTNodeBase{
        public:
            virtual ~ASTNodeBase()=default;
            virtual Evaluator::EvalResult eval(Frame::Env&,bool tail_position) const =0;
    };

    //AST节点的句柄，内部是shared_ptr
    //重载了->和*，用起来就像一个指针
    class ASTNode{
        public:
            std::shared_ptr<ASTNodeBase> root;
            ASTNode(ASTNodeBase*);
            explicit ASTNode(std::shared_ptr<ASTNodeBase>);
            ASTNodeBase* operator->() const;
            ASTNodeBase& operator*() const;
            [[nodiscard]]ASTNodeBase* get() const;
    };
}

namespace Analyzer{
    //把datum分析成AST，环境里存的是名字到词法地址的映射
    AST::ASTNode analyze(const Datum_Utility::Datum&,Frame::CompileEnv&);
}

#endif
