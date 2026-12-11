#include"Evaluator.h"
#include"Analyzer.h"
#include"DatumUtil.h"
#include"Exception.h"

#include<cstdint>
#include<iostream>
#include<ostream>
#include<stdexcept>
#include<string>
#include<utility>
#include<vector>

namespace Evaluator{
    namespace{
        //数值运算
        //项目只有整数和精确有理数，统一用分子/分母表示
        //分母永远为正，负号放在分子上，比较和运算就不用再分情况
        struct Fraction{
            long long numerator_=0;
            long long denominator_=1;
        };

        //约分并检查范围
        //中间运算用__int128，避免两个int相乘就溢出；
        //约分以后如果还超int范围，说明结果确实存不下，必须报错而不是让它悄悄回绕。
        //检查放在约分之后是有原因的：中间值可能暂时超出int范围（比如 2000000000/2），
        //约完可能正好落回范围内，太早报错会误伤合法输入。
        //符号统一挂在分子上（分母永远为正），后面的比较就只需要交叉相乘，不用再分情况
        Fraction normalize(__int128 numerator,__int128 denominator,const char* who){
            if(denominator==0){
                throw SchemeException::Evaluator_Error(std::string(who)+": division by zero");
            }
            if(denominator<0){
                numerator=-numerator;
                denominator=-denominator;
            }
            __int128 a=numerator<0?-numerator:numerator;
            __int128 b=denominator;
            while(b!=0){
                const __int128 remainder=a%b;
                a=b;
                b=remainder;
            }
            if(a!=0){
                numerator/=a;
                denominator/=a;
            }
            if(numerator<INT32_MIN||numerator>INT32_MAX||denominator<0||denominator>INT32_MAX){
                throw SchemeException::Evaluator_Error(std::string(who)+": numeric result is out of range");
            }
            Fraction result;
            result.numerator_=(long long)numerator;
            result.denominator_=(long long)denominator;
            return (result);
        }

        //把Datum转成分子/分母，不是数字就报类型错误。
        //整数直接给分母1，不经过gcd；有理数要先约分，因为Reader读进来的 2/4
        //还是原样存的，运算前统一成最简形式，后面就不用到处补约分。
        //类型检查放在这里，各个原语就不用自己判断参数是不是数字了
        Fraction to_fraction(const Datum& value,const char* who){
            if(value.getType()==Datum_Type::D_Integer){
                return {as<IntegerDatum>(value)->value,1};
            }
            if(value.getType()==Datum_Type::D_Rational){
                const std::pair<int,int> fraction=as<RationalNumberDatum>(value)->value;
                return (normalize(fraction.first,fraction.second,who));
            }
            throw SchemeException::Unexpected_Type(std::string(who)+": expected a number");
        }

        //把分子/分母转回Datum，分母为1时给整数。
        //这是项目规定的表示：结果能化简成整数就存成IntegerDatum，
        //所以 (/ 6 3) 打印2而不是2/1，(= (/ 6 3) 2) 也是#t
        Datum from_fraction(const Fraction& value){
            if(value.denominator_==1){
                return (make_integer((int)value.numerator_));
            }
            return (Datum(std::make_shared<RationalNumberDatum>(std::make_pair((int)value.numerator_,(int)value.denominator_))));
        }

        //纯整数的结果：只要检查范围，不用约分
        //整数运算是最常见的情况，跳过gcd能省掉128位的除法
        Fraction whole(long long value,const char* who){
            if(value<INT32_MIN||value>INT32_MAX){
                throw SchemeException::Evaluator_Error(std::string(who)+": numeric result is out of range");
            }
            Fraction result;
            result.numerator_=value;
            result.denominator_=1;
            return (result);
        }

        //下面四个运算都先看两边是不是整数
        //是整数就直接算，只有出现有理数时才走约分那条路。
        //整数分支不需要__int128：两个int32相加或相乘，结果一定落在int64里，
        //用long long算完再查一次范围就够了；有理数分支才需要交叉相乘的宽中间量
        Fraction add(const Fraction& a,const Fraction& b){
            if(a.denominator_==1&&b.denominator_==1){
                return (whole(a.numerator_+b.numerator_,"+"));
            }
            return (normalize((__int128)a.numerator_*b.denominator_+(__int128)b.numerator_*a.denominator_,(__int128)a.denominator_*b.denominator_,"+"));
        }

        Fraction subtract(const Fraction& a,const Fraction& b){
            if(a.denominator_==1&&b.denominator_==1){
                return (whole(a.numerator_-b.numerator_,"-"));
            }
            return (normalize((__int128)a.numerator_*b.denominator_-(__int128)b.numerator_*a.denominator_,(__int128)a.denominator_*b.denominator_,"-"));
        }

        Fraction multiply(const Fraction& a,const Fraction& b){
            if(a.denominator_==1&&b.denominator_==1){
                return (whole(a.numerator_*b.numerator_,"*"));
            }
            return (normalize((__int128)a.numerator_*b.numerator_,(__int128)a.denominator_*b.denominator_,"*"));
        }

        Fraction divide(const Fraction& a,const Fraction& b){
            if(b.numerator_==0){
                throw SchemeException::Evaluator_Error("/: division by zero");
            }
            //整数除法能整除时结果还是整数，也不用约分
            if(a.denominator_==1&&b.denominator_==1&&a.numerator_%b.numerator_==0){
                return (whole(a.numerator_/b.numerator_,"/"));
            }
            return (normalize((__int128)a.numerator_*b.denominator_,(__int128)a.denominator_*b.numerator_,"/"));
        }

        //比较两个数，返回-1/0/1
        //都是整数时直接比，否则交叉相乘，a/b 和 c/d 比大小就变成 ad 和 cb 比大小
        int compare(const Fraction& a,const Fraction& b){
            if(a.denominator_==1&&b.denominator_==1){
                if(a.numerator_<b.numerator_){
                    return (-1);
                }
                if(a.numerator_>b.numerator_){
                    return (1);
                }
                return (0);
            }
            const __int128 left=(__int128)a.numerator_*b.denominator_;
            const __int128 right=(__int128)b.numerator_*a.denominator_;
            if(left<right){
                return (-1);
            }
            if(left>right){
                return (1);
            }
            return (0);
        }

        //参数检查
        //参数个数必须正好是count
        void expect(const Arguments& arguments,size_t count,const char* who){
            if(arguments.size()!=count){
                throw SchemeException::Evaluator_Error(std::string(who)+": expected "+std::to_string(count)+" argument(s), got "+std::to_string(arguments.size()));
            }
        }

        //参数个数至少是count
        void expect_at_least(const Arguments& arguments,size_t count,const char* who){
            if(arguments.size()<count){
                throw SchemeException::Evaluator_Error(std::string(who)+": expected at least "+std::to_string(count)+" argument(s), got "+std::to_string(arguments.size()));
            }
        }

        //过程调用
        //真正调用一个过程，返回EvalResult
        //非过程值在这里就拦住；返回TailCall由上层蹦床继续处理
        EvalResult invoke(const Datum& procedure,const Arguments& arguments,Env& environment){
            const Datum_Type type=procedure.getType();
            if(type!=Datum_Type::D_Primitive&&type!=Datum_Type::D_Closure){
                throw SchemeException::Unexpected_Type("attempt to call a value that is not a procedure");
            }
            //这里不复制shared_ptr：调用期间procedure一定活着，
            //直接取原始指针可以少一次引用计数的加减
            const ProcedureDatum* callable=static_cast<const ProcedureDatum*>(procedure.base.get());
            return (callable->apply(arguments,environment));
        }
    }

    EvalResult::EvalResult(Datum value):result(std::move(value)){}
    EvalResult::EvalResult(TailCall call):result(std::move(call)){}

    EvalResult EvalResult::tail_call(Datum procedure,std::vector<Datum> arguments,std::shared_ptr<Env> environment){
        return (TailCall{std::move(procedure),std::move(arguments),std::move(environment)});
    }

    ProcedureDatum::ProcedureDatum(Datum_Type type):DatumBase(type){}

    //过程和Void都没有可读回的外部表示，按项目约定打印成这种形式
    void ProcedureDatum::write(std::ostream& output) const{
        output<<"#<procedure>";
    }

    PrimitiveProcedure::PrimitiveProcedure(std::string name,std::function<Datum(const Arguments&)> function)
        :ProcedureDatum(Datum_Type::D_Primitive),name(std::move(name)),function(std::move(function)){}

    //原语本身不再产生尾调用，参数检查都写在各自的lambda里
    EvalResult PrimitiveProcedure::apply(const Arguments& arguments,Env&) const{
        return (EvalResult(function(arguments)));
    }

    ClosureProcedure::ClosureProcedure(std::vector<std::string> parameters,std::optional<std::string> rest_parameter,std::vector<ASTNode> body,std::shared_ptr<Env> captured_environment)
        :ProcedureDatum(Datum_Type::D_Closure),parameters(std::move(parameters)),rest_parameter(std::move(rest_parameter)),body(std::move(body)),captured_environment(std::move(captured_environment)){}

    //调用闭包
    //参数个数不对先拦住：固定参数必须正好N个；带rest时至少N个，多出来的进rest。
    //然后新建一帧，父环境就是闭包捕获的那个环境，固定参数按顺序占槽位，
    //剩下的参数打成proper list给rest参数（没有多余的参数时rest是空表）。
    //函数体最后一项放在尾位置，它如果产生TailCall就原样往上交，不在这里执行，
    //这样尾递归转多少圈，C++栈深度都停在同一个位置
    EvalResult ClosureProcedure::apply(const Arguments& arguments,Env&) const{
        if(body.empty()){
            throw SchemeException::Evaluator_Error("procedure has an empty body");
        }
        if(arguments.size()<parameters.size()||(!rest_parameter&&arguments.size()!=parameters.size())){
            throw SchemeException::Evaluator_Error("wrong number of arguments: expected "+std::to_string(parameters.size())+(rest_parameter?" or more":"")+", got "+std::to_string(arguments.size()));
        }

        std::shared_ptr<Env> frame=std::make_shared<Env>(captured_environment);
        for(size_t i=0;i<parameters.size();++i){
            frame->add(arguments[i]);
        }
        if(rest_parameter){
            std::vector<Datum> rest(arguments.begin()+(std::ptrdiff_t)parameters.size(),arguments.end());
            frame->add(make_list(rest));
        }

        for(size_t i=0;i+1<body.size();++i){
            evaluate(*body[i].get(),*frame,false);
        }
        return (body.back()->eval(*frame,true));
    }

    //求值入口
    //节点返回的可能是值，也可能是尾调用；是尾调用就换一组参数重新分派，
    //用循环代替递归，所以尾递归调用多少次都不会把C++栈撑爆。
    //这里如果改成递归调用evaluate，尾调用又会变成真正的C++递归，优化就白做了。
    //返回时用move把值从variant里搬出来，避免多一次引用计数
    Datum evaluate(const ASTNodeBase& node,Env& environment,bool tail_position){
        EvalResult result=node.eval(environment,tail_position);
        while(auto* call=std::get_if<TailCall>(&result.result)){
            result=invoke(call->procedure,Arguments{call->arguments.data(),call->arguments.size()},*call->environment);
        }
        return (std::move(std::get<Datum>(result.result)));
    }

    //外部调用过程，比如解释器自己要用的时候
    //和evaluate一样，TailCall也在循环里消化掉。
    //两个函数是两条入口，蹦床规则必须完全一致：
    //只要有一处把TailCall当普通值返回，尾调用就会漏到调用者手里，栈就不平了
    Datum apply(const Datum& procedure,const Arguments& arguments,Env& environment){
        EvalResult result=invoke(procedure,arguments,environment);
        while(auto* call=std::get_if<TailCall>(&result.result)){
            result=invoke(call->procedure,Arguments{call->arguments.data(),call->arguments.size()},*call->environment);
        }
        return (std::move(std::get<Datum>(result.result)));
    }

    //建全局环境：先往编译期环境登记名字，再往运行时环境压入对应的原语。
    //两边的添加顺序必须完全一样，槽位号才对得上。
    //这份名单（共24个原语）也要和oj_main.cpp里ANALYZER模式登记的名字一致，
    //否则同一条表达式在两种模式下会解析到不同的槽位
    std::shared_ptr<Env> make_global_environment(CompileEnv& compile_environment){
        std::shared_ptr<Env> environment=std::make_shared<Env>();
        const auto install=[&](const std::string& name,std::function<Datum(const Arguments&)> function){
            compile_environment.add(name);
            environment->add(Datum(std::make_shared<PrimitiveProcedure>(name,std::move(function))));
        };

        //加法：零个参数返回0，多个参数从左往右累加
        install("+",[](const Arguments& arguments)->Datum{
            Fraction total{0,1};
            for(const auto& argument:arguments){
                total=add(total,to_fraction(argument,"+"));
            }
            return (from_fraction(total));
        });

        //减法：一个参数取相反数，多个参数从左往右减
        install("-",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,1,"-");
            Fraction total=to_fraction(arguments[0],"-");
            if(arguments.size()==1){
                return (from_fraction(normalize(-total.numerator_,total.denominator_,"-")));
            }
            for(size_t i=1;i<arguments.size();++i){
                total=subtract(total,to_fraction(arguments[i],"-"));
            }
            return (from_fraction(total));
        });

        //乘法：零个参数返回1
        install("*",[](const Arguments& arguments)->Datum{
            Fraction total{1,1};
            for(const auto& argument:arguments){
                total=multiply(total,to_fraction(argument,"*"));
            }
            return (from_fraction(total));
        });

        //除法：一个参数求倒数，多个参数从左往右除，除零由divide报错
        install("/",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,1,"/");
            Fraction total=to_fraction(arguments[0],"/");
            if(arguments.size()==1){
                return (from_fraction(divide(Fraction{1,1},total)));
            }
            for(size_t i=1;i<arguments.size();++i){
                total=divide(total,to_fraction(arguments[i],"/"));
            }
            return (from_fraction(total));
        });

        //相等：相邻两个逐个比，任意一对不等就是#f
        install("=",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,1,"=");
            for(size_t i=1;i<arguments.size();++i){
                if(compare(to_fraction(arguments[i-1],"="),to_fraction(arguments[i],"="))!=0){
                    return (make_boolean(false));
                }
            }
            return (make_boolean(true));
        });

        //小于
        install("<",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,1,"<");
            for(size_t i=1;i<arguments.size();++i){
                if(compare(to_fraction(arguments[i-1],"<"),to_fraction(arguments[i],"<"))>=0){
                    return (make_boolean(false));
                }
            }
            return (make_boolean(true));
        });

        //大于
        install(">",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,1,">");
            for(size_t i=1;i<arguments.size();++i){
                if(compare(to_fraction(arguments[i-1],">"),to_fraction(arguments[i],">"))<=0){
                    return (make_boolean(false));
                }
            }
            return (make_boolean(true));
        });

        //小于等于
        install("<=",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,1,"<=");
            for(size_t i=1;i<arguments.size();++i){
                if(compare(to_fraction(arguments[i-1],"<="),to_fraction(arguments[i],"<="))>0){
                    return (make_boolean(false));
                }
            }
            return (make_boolean(true));
        });

        //大于等于
        install(">=",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,1,">=");
            for(size_t i=1;i<arguments.size();++i){
                if(compare(to_fraction(arguments[i-1],">="),to_fraction(arguments[i],">="))<0){
                    return (make_boolean(false));
                }
            }
            return (make_boolean(true));
        });

        //cons：第二个参数不必是列表，所以(a . b)也能造出来
        install("cons",[](const Arguments& arguments)->Datum{
            expect(arguments,2,"cons");
            return (make_pair(arguments[0],arguments[1]));
        });

        //car：参数必须是Pair，空表不行
        install("car",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"car");
            if(!is_pair(arguments[0])){
                throw SchemeException::Unexpected_Type("car: expected a pair");
            }
            return (car_of(arguments[0]));
        });

        //cdr：结果可以是任意值
        install("cdr",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"cdr");
            if(!is_pair(arguments[0])){
                throw SchemeException::Unexpected_Type("cdr: expected a pair");
            }
            return (cdr_of(arguments[0]));
        });

        //list：把参数按顺序拼成proper list
        install("list",[](const Arguments& arguments)->Datum{
            return (make_list(std::vector<Datum>(arguments.begin(),arguments.end())));
        });

        //pair?：判断是不是Pair
        install("pair?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"pair?");
            return (make_boolean(is_pair(arguments[0])));
        });

        //null?：判断是不是空表
        install("null?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"null?");
            return (make_boolean(is_nil(arguments[0])));
        });

        //list?：一路沿cdr走，最后落在空表上才是proper list
        install("list?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"list?");
            Datum current=arguments[0];
            while(is_pair(current)){
                current=cdr_of(current);
            }
            return (make_boolean(is_nil(current)));
        });

        //not：只有#f为假，其他都是真
        install("not",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"not");
            return (make_boolean(!is_true(arguments[0])));
        });

        //boolean?：判断是不是布尔值
        install("boolean?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"boolean?");
            return (make_boolean(arguments[0].getType()==Datum_Type::D_Boolean));
        });

        //number?：整数和有理性都算数字
        install("number?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"number?");
            return (make_boolean(is_number(arguments[0])));
        });

        //symbol?：字符串不是符号
        install("symbol?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"symbol?");
            return (make_boolean(arguments[0].getType()==Datum_Type::D_Symbol));
        });

        //eq?：只做身份比较，三个例外是整数按值、布尔按值、符号按名字
        //有理数和字符按对象身份比，这是项目规定的行为
        install("eq?",[](const Arguments& arguments)->Datum{
            expect(arguments,2,"eq?");
            const Datum& a=arguments[0];
            const Datum& b=arguments[1];
            if(a.base.get()==b.base.get()){
                return (make_boolean(true));
            }
            if(a.getType()==Datum_Type::D_Integer&&b.getType()==Datum_Type::D_Integer){
                return (make_boolean(as<IntegerDatum>(a)->value==
                                     as<IntegerDatum>(b)->value));
            }
            if(a.getType()==Datum_Type::D_Boolean&&b.getType()==Datum_Type::D_Boolean){
                return (make_boolean(as<BooleanDatum>(a)->value==
                                     as<BooleanDatum>(b)->value));
            }
            if(a.getType()==Datum_Type::D_Symbol&&b.getType()==Datum_Type::D_Symbol){
                return (make_boolean(symbol_text(a)==symbol_text(b)));
            }
            return (make_boolean(false));
        });

        //equal?：结构和内容都比较，递归到最里层
        install("equal?",[](const Arguments& arguments)->Datum{
            expect(arguments,2,"equal?");
            return (make_boolean(datum_equal(arguments[0],arguments[1])));
        });

        //write：按可读表示输出，不换行，返回Void
        install("write",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"write");
            arguments[0].base->write(std::cout);
            return (make_void());
        });

        //newline：输出一个换行，返回Void
        install("newline",[](const Arguments& arguments)->Datum{
            expect(arguments,0,"newline");
            std::cout<<'\n';
            return (make_void());
        });

        return (environment);
    }
}
