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
    //一次调用的实参的封装
    //只读
    struct Arguments{
        const Datum* data_=nullptr;//指向实参数组的首地址
        size_t count_=0;//参数个数
        //返回实参个数
        [[nodiscard]]size_t size() const{
            return count_;
        }
        //判断实参个数是否为0
        [[nodiscard]]bool empty() const{
            return count_==0;
        }
        //返回角标index的实参
        //注意：这里并未检查越界！
        const Datum& operator[](size_t index) const{
            return data_[index];
        }
        //返回第1个实参的地址(&data_[0])
        const Datum* begin() const{
            return data_;
        }
        //返回指向最后一个实参的下一位的指针，data_.end()
        const Datum* end() const{
            return data_+count_;
        }
    };
    //一次尾调用
    //包括：过程、实参、调用点所在的环境
    struct TailCall{
        Datum procedure;//过程/函数
        std::vector<Datum> arguments;//实参
        std::shared_ptr<Env> environment;//一个运行帧环境
    };
    //一次求值的结果
    //要么是值，要么是一个还没执行的尾调用
    class EvalResult{
        public:
            std::variant<Datum,TailCall> result;
            EvalResult(Datum);
            EvalResult(TailCall);
            static EvalResult tail_call(Datum,std::vector<Datum>,std::shared_ptr<Env>);
    };
    //所有过程值的基类：原语、闭包都继承它
    class ProcedureDatum:public DatumBase{
        public:
            explicit ProcedureDatum(Datum_Type);
            void write(std::ostream&) const override;
            virtual EvalResult apply(const Arguments&,Env&) const=0;
    };
    //原语
    //一个c++函数，参数个数和类型在函数自己里检查
    class PrimitiveProcedure:public ProcedureDatum{
        private:
            std::string name;//函数名
            std::function<Datum(const Arguments&)> function;//函数
        public:
            //函数包装器，std::function<Datum(const Arguments&)>表示一个输入const Arguments&后返回Datum的函数
            PrimitiveProcedure(std::string,std::function<Datum(const Arguments&)>);
            EvalResult apply(const Arguments&,Env&) const override;
    };
    //闭包
    //参数表、可选rest参数、函数体，以及定义时捕获的环境
    class ClosureProcedure:public ProcedureDatum{
        private:
            std::vector<std::string> parameters;//实参表
            std::optional<std::string> rest_parameter;//剩余参数表，若不为reset则为nullopt
            std::vector<ASTNode> body;//函数体
            std::shared_ptr<Env> captured_environment;//一个运行帧环境
        public:
            ClosureProcedure(std::vector<std::string>,std::optional<std::string>,std::vector<ASTNode>,std::shared_ptr<Env>);
            EvalResult apply(const Arguments&,Env&) const override;
    };
    Datum evaluate(const ASTNodeBase&,Env&,bool tail_position=false);
    Datum apply(const Datum&,const Arguments&,Env&);
    std::shared_ptr<Env> make_global_environment(CompileEnv&);
}

#endif