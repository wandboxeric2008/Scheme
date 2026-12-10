#ifndef SCHEME_PRO_EVALUATOR_H
#define SCHEME_PRO_EVALUATOR_H

#include"Datum.h"
#include"Frame.h"

#include<functional>
#include<memory>
#include<optional>
#include<string>
#include<variant>
#include<vector>

namespace AST{
    class ASTNode;
    class ASTNodeBase;
}

namespace Evaluator{
    using namespace Datum_Utility;
    using namespace Frame;
    using namespace AST;

    //一次尾调用：过程、实参、调用点所在的环境
    //求值遇到它不会真的调用，而是把这三个东西交回给蹦床重新分派，
    //尾递归因此不会增长C++调用栈
    struct TailCall{
        Datum procedure;
        std::vector<Datum> arguments;
        std::shared_ptr<Env> environment;
    };

    //一次求值的结果：要么是值，要么是一个还没执行的尾调用
    class EvalResult{
        public:
            std::variant<Datum,TailCall> result;

            EvalResult(Datum);
            EvalResult(TailCall);
            static EvalResult tail_call(Datum,std::vector<Datum>,std::shared_ptr<Env>);
    };

    //所有过程值的基类：原语和闭包都从这里派生
    class ProcedureDatum:public DatumBase{
        public:
            explicit ProcedureDatum(Datum_Type);
            void write(std::ostream&) const override;
            virtual EvalResult apply(const std::vector<Datum>&,Env&) const =0;
    };

    //原语：包一个C++函数，参数个数和类型在函数自己里检查
    class PrimitiveProcedure:public ProcedureDatum{
        std::string name;
        std::function<Datum(const std::vector<Datum>&)> function;
        public:
            PrimitiveProcedure(std::string,std::function<Datum(const std::vector<Datum>&)>);
            EvalResult apply(const std::vector<Datum>&,Env&) const override;
    };

    //闭包：参数表、可选rest参数、函数体，以及定义时捕获的环境
    class ClosureProcedure:public ProcedureDatum{
        std::vector<std::string> parameters;
        std::optional<std::string> rest_parameter;
        std::vector<ASTNode> body;
        std::shared_ptr<Env> captured_environment;
        public:
            ClosureProcedure(std::vector<std::string>,std::optional<std::string>,std::vector<ASTNode>,std::shared_ptr<Env>);
            EvalResult apply(const std::vector<Datum>&,Env&) const override;
    };

    //求值入口：把尾调用在循环里消化掉，最后返回一个值
    Datum evaluate(const ASTNodeBase&,Env&,bool tail_position=false);

    //按过程值调用，供解释器内部使用
    Datum apply(const Datum&,const std::vector<Datum>&,Env&);

    //建立全局环境：先登记原语名字，再放入对应的过程值
    std::shared_ptr<Env> make_global_environment(CompileEnv&);
}

#endif
