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
        //一个数的值(integer/rational)
        //都转换成分数，负号给分子
        struct Fraction{
            long long numerator_=0;
            long long denominator_=1;
        };
        //返回约分后的分数，int溢出则报错退出
        Fraction normalize(__int128 numerator,__int128 denominator,const char* who){
            //中间运算用__int128避免溢出
            //约分结果超int范围则报错退出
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
                a=b,b=remainder;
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
            return result;
        }
        //把Datum转成"分子/分母"，类型错误则报错退出
        //who是一个过程/函数名
        Fraction to_fraction(const Datum& value,const char* who){
        //整数分母为1
        //有理数要约分
            if(value.getType()==Datum_Type::D_Integer){
                return {as<IntegerDatum>(value)->value,1};
            }
            if(value.getType()==Datum_Type::D_Rational){
                const std::pair<int,int> fraction=as<RationalNumberDatum>(value)->value;
                return normalize(fraction.first,fraction.second,who);
            }
            throw SchemeException::Unexpected_Type(std::string(who)+": expected a number");
        }
        //把分子/分母转回Datum并返回
        //分母为1时给整数
        Datum from_fraction(const Fraction& value){
            if(value.denominator_==1){
                return make_integer((int)value.numerator_);
            }
            return Datum(std::make_shared<RationalNumberDatum>(std::make_pair((int)value.numerator_,(int)value.denominator_)));
        }
        //检查并返回纯整数的运算结果
        //不约分
        //溢出则报错
        Fraction whole(long long value,const char* who){
            if(value<INT32_MIN||value>INT32_MAX){
                throw SchemeException::Evaluator_Error(std::string(who)+": numeric result is out of range");
            }
            Fraction result;
            result.numerator_=value;
            result.denominator_=1;
            return result;
        }

        //这四个函数都是：整数直接干，分数才处理

        //加法函数
        Fraction add(const Fraction& a,const Fraction& b){
            //都是整数就直接加
            //有理数则通分
            if(a.denominator_==1&&b.denominator_==1){
                return whole(a.numerator_+b.numerator_,"+");
            }
            return normalize((__int128)a.numerator_*b.denominator_+(__int128)b.numerator_*a.denominator_,(__int128)a.denominator_*b.denominator_,"+");
        }
        //减法函数
        Fraction subtract(const Fraction& a,const Fraction& b){
            if(a.denominator_==1&&b.denominator_==1){
                return whole(a.numerator_-b.numerator_,"-");
            }
            return normalize((__int128)a.numerator_*b.denominator_-(__int128)b.numerator_*a.denominator_,(__int128)a.denominator_*b.denominator_,"-");
        }
        //乘法函数
        Fraction multiply(const Fraction& a,const Fraction& b){
            if(a.denominator_==1&&b.denominator_==1){
                return whole(a.numerator_*b.numerator_,"*");
            }
            return normalize((__int128)a.numerator_*b.numerator_,(__int128)a.denominator_*b.denominator_,"*");
        }
        //除法函数
        Fraction divide(const Fraction& a,const Fraction& b){
            if(b.numerator_==0){
                throw SchemeException::Evaluator_Error("/: division by zero");
            }
            //能整除则还是整数，否则是分数
            if(a.denominator_==1&&b.denominator_==1&&a.numerator_%b.numerator_==0){
                return whole(a.numerator_/b.numerator_,"/");
            }
            return normalize((__int128)a.numerator_*b.denominator_,(__int128)a.denominator_*b.numerator_,"/");
        }
        //比较两个数，返回-1(a<b)/0(=)/1(a>b)
        int compare(const Fraction& a,const Fraction& b){
            //都是整数时直接比，否则交叉相乘
            if(a.denominator_==1&&b.denominator_==1){
                if(a.numerator_<b.numerator_){
                    return -1;
                }
                if(a.numerator_>b.numerator_){
                    return 1;
                }
                return 0;
            }
            const __int128 left=(__int128)a.numerator_*b.denominator_;
            const __int128 right=(__int128)b.numerator_*a.denominator_;
            if(left<right){
                return -1;
            }
            if(left>right){
                return 1;
            }
            return 0;
        }
        //检查参数个数是否为count，who为过程/函数名
        void expect(const Arguments& arguments,size_t count,const char* who){
            if(arguments.size()!=count){
                throw SchemeException::Evaluator_Error(std::string(who)+": expected "+std::to_string(count)+" argument(s), got "+std::to_string(arguments.size()));
            }
            return;
        }
        //检查参数个数是否不少于count，who为过程/函数名
        void expect_at_least(const Arguments& arguments,size_t count,const char* who){
            if(arguments.size()<count){
                throw SchemeException::Evaluator_Error(std::string(who)+": expected at least "+std::to_string(count)+" argument(s), got "+std::to_string(arguments.size()));
            }
            return;
        }
        //调用过程procedure，计算并返回结果
        EvalResult invoke(const Datum& procedure,const Arguments& arguments,Env& environment){
            const Datum_Type type=procedure.getType();
            if(type!=Datum_Type::D_Primitive&&type!=Datum_Type::D_Closure){
                throw SchemeException::Unexpected_Type("attempt to call a value that is not a procedure");
            }
            //直接取原始指针，省去引用计数的改变
            const ProcedureDatum* callable=(ProcedureDatum*)procedure.base.get();
            return callable->apply(arguments,environment);
        }
    }
    EvalResult::EvalResult(Datum value):result(std::move(value)){}
    EvalResult::EvalResult(TailCall call):result(std::move(call)){}
    //根据输入创建一个尾调用并返回（记录下来等待蹦床机制处理）
    EvalResult EvalResult::tail_call(Datum procedure,std::vector<Datum> arguments,std::shared_ptr<Env> environment){
        return TailCall{std::move(procedure),std::move(arguments),std::move(environment)};
    }
    //根据type创建一个过程/函数块
    ProcedureDatum::ProcedureDatum(Datum_Type type):DatumBase(type){}
    //过程和Void都没有可读回的外部表示，按项目约定打印成这种形式
    void ProcedureDatum::write(std::ostream& output) const{
        output<<"#<procedure>";
    }
    //根据输入创建一个函数/过程（原语）
    //ProcedureDatum(Datum_Type::D_Primitive)是在初始化父类
    PrimitiveProcedure::PrimitiveProcedure(std::string name,std::function<Datum(const Arguments&)> function):ProcedureDatum(Datum_Type::D_Primitive),name(std::move(name)),function(std::move(function)){}
    //计算并返回值
    //原语本身不再产生尾调用，参数检查都已各自处理
    EvalResult PrimitiveProcedure::apply(const Arguments& arguments,Env&) const{
        return EvalResult(function(arguments));
    }
    //创建闭包
    ClosureProcedure::ClosureProcedure(std::vector<std::string> parameters,std::optional<std::string> rest_parameter,std::vector<ASTNode> body,std::shared_ptr<Env> captured_environment):ProcedureDatum(Datum_Type::D_Closure),parameters(std::move(parameters)),rest_parameter(std::move(rest_parameter)),body(std::move(body)),captured_environment(std::move(captured_environment)){}
    //调用闭包返回结果
    EvalResult ClosureProcedure::apply(const Arguments& arguments,Env&) const{
    //- 若闭包过程为空，报错退出
    //- 若参数个数不对
    //    - 若参数过少，报错退出
    //    - 若参数个数过多
    //        - 若不带reset，报错退出；否则继续
    //        - 若带reset，多余参数存进rest并继续
    //- 新建一个运行帧，父环境为闭包环境，固定参数占相应槽位。如果有reset，创建rest（初始为空列表）并将多余参数打包成proper-list加入
    //- 调用循环求值函数，算出除了尾项的所有
    //- 函数体最后一项放在尾位置，直接返回结果（值/tailcall）
        if(body.empty()){
            throw SchemeException::Evaluator_Error("procedure has an empty body");
        }
        if(arguments.size()<parameters.size()||(!rest_parameter&&arguments.size()!=parameters.size())){
            throw SchemeException::Evaluator_Error("wrong number of arguments: expected "+std::to_string(parameters.size())+(rest_parameter?" or more":"")+", got "+std::to_string(arguments.size()));
        }
        std::shared_ptr<Env> frame=std::make_shared<Env>(captured_environment);
        for(size_t i=0;i<parameters.size();i++){
            frame->add(arguments[i]);
        }
        if(rest_parameter){
            //【dsh】用下标循环而不是 begin()+n 构造区间：rest-only 且 0 实参时 begin() 是空指针，
            //【dsh】对空指针做算术是未定义行为
            std::vector<Datum> rest;//剩余参数表
            rest.reserve(arguments.size()-parameters.size());
            for(size_t i=parameters.size();i<arguments.size();i++){
                rest.push_back(arguments[i]);
            }
            frame->add(make_list(rest));
        }
        for(size_t i=0;i+1<body.size();i++){
            evaluate(*body[i].get(),*frame,false);
        }
        return body.back()->eval(*frame,true);
    }
    //求值并返回
    Datum evaluate(const ASTNodeBase& node,Env& environment,bool tail_position){
    //是尾调用就换一组参数重新分派
    //用循环代替递归，避免撑爆C++栈空间
    //返回时用move把值从variant里搬出来，避免多一次引用计数
        EvalResult result=node.eval(environment,tail_position);
        //如果result.result是尾调用，用循环代替递归计算结果
        while(auto* call=std::get_if<TailCall>(&result.result)){
            result=invoke(call->procedure,Arguments{call->arguments.data(),call->arguments.size()},*call->environment);
        }
        return std::move(std::get<Datum>(result.result));
    }
    //求值并返回
    Datum apply(const Datum& procedure,const Arguments& arguments,Env& environment){
        EvalResult result=invoke(procedure,arguments,environment);
        //同evaluate，tailcall用循环解决
        while(auto* call=std::get_if<TailCall>(&result.result)){
            result=invoke(call->procedure,Arguments{call->arguments.data(),call->arguments.size()},*call->environment);
        }
        return std::move(std::get<Datum>(result.result));
    }
    //建立全局环境，并做好准备工作
    std::shared_ptr<Env> make_global_environment(CompileEnv& compile_environment){
    //- 全局环境登记所有函数（add对应的原语）
    //- 与oj_main.cpp里ANALYZER模式登记的顺序、名字一致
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
            return from_fraction(total);
        });
        //减法：一个参数返回相反数，多个参数从左往右减
        install("-",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,1,"-");
            Fraction total=to_fraction(arguments[0],"-");
            if(arguments.size()==1){
                return from_fraction(normalize(-total.numerator_,total.denominator_,"-"));
            }
            for(size_t i=1;i<arguments.size();i++){
                total=subtract(total,to_fraction(arguments[i],"-"));
            }
            return from_fraction(total);
        });
        //乘法：零个参数返回1
        install("*",[](const Arguments& arguments)->Datum{
            Fraction total{1,1};
            for(const auto& argument:arguments){
                total=multiply(total,to_fraction(argument,"*"));
            }
            return from_fraction(total);
        });
        //除法：一个参数求倒数，多个参数从左往右除，除零由divide报错
        install("/",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,1,"/");
            Fraction total=to_fraction(arguments[0],"/");
            if(arguments.size()==1){
                return from_fraction(divide(Fraction{1,1},total));
            }
            for(size_t i=1;i<arguments.size();i++){
                total=divide(total,to_fraction(arguments[i],"/"));
            }
            return from_fraction(total);
        });
        //【dsh】五个比较过程按 R5RS 要求至少两个参数：单参数没有可比较的对象，直接报错
        //相等：相邻两个逐个比，任意一对不等就是#f
                install("=",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,2,"=");
            bool matches=true;
            Fraction previous=to_fraction(arguments[0],"=");
            for(size_t i=1;i<arguments.size();i++){
                const Fraction current=to_fraction(arguments[i],"=");
                if(compare(previous,current)!=0){
                    matches=false;
                }
                previous=current;
            }
            return make_boolean(matches);
        });
        //【dsh】同上：至少两个参数
        //小于：从左到右严格单增
        install("<",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,2,"<");
            bool matches=true;
            Fraction previous=to_fraction(arguments[0],"<");
            for(size_t i=1;i<arguments.size();i++){
                const Fraction current=to_fraction(arguments[i],"<");
                if(compare(previous,current)>=0){
                    matches=false;
                }
                previous=current;
            }
            return make_boolean(matches);
        });
        //【dsh】同上：至少两个参数
        //大于：从左到右严格单减
        install(">",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,2,">");
            bool matches=true;
            Fraction previous=to_fraction(arguments[0],">");
            for(size_t i=1;i<arguments.size();i++){
                const Fraction current=to_fraction(arguments[i],">");
                if(compare(previous,current)<=0){
                    matches=false;
                }
                previous=current;
            }
            return make_boolean(matches);
        });
        //【dsh】同上：至少两个参数
        //小于等于：从左到右单调不减
        install("<=",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,2,"<=");
            bool matches=true;
            Fraction previous=to_fraction(arguments[0],"<=");
            for(size_t i=1;i<arguments.size();i++){
                const Fraction current=to_fraction(arguments[i],"<=");
                if(compare(previous,current)>0){
                    matches=false;
                }
                previous=current;
            }
            return make_boolean(matches);
        });
        //【dsh】同上：至少两个参数
        //大于等于：从左到右单调不增
        install(">=",[](const Arguments& arguments)->Datum{
            expect_at_least(arguments,2,">=");
            bool matches=true;
            Fraction previous=to_fraction(arguments[0],">=");
            for(size_t i=1;i<arguments.size();i++){
                const Fraction current=to_fraction(arguments[i],">=");
                if(compare(previous,current)<0){
                    matches=false;
                }
                previous=current;
            }
            return make_boolean(matches);
        });
        //cons：第二个参数不必是列表
        install("cons",[](const Arguments& arguments)->Datum{
            expect(arguments,2,"cons");
            return make_pair(arguments[0],arguments[1]);
        });
        //car：参数必须是Pair，空表不行
        install("car",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"car");
            if(!is_pair(arguments[0])){
                throw SchemeException::Unexpected_Type("car: expected a pair");
            }
            return car_of(arguments[0]);
        });
        //cdr：结果可以是任意值
        install("cdr",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"cdr");
            if(!is_pair(arguments[0])){
                throw SchemeException::Unexpected_Type("cdr: expected a pair");
            }
            return cdr_of(arguments[0]);
        });
        //list：把参数按顺序拼成proper-list
        install("list",[](const Arguments& arguments)->Datum{
            //【dsh】同样用下标循环：(list) 在尾调用位置时实参是空 vector，begin()/end() 都是空指针，
            //【dsh】从空指针构造区间是未定义行为
            std::vector<Datum> items;
            items.reserve(arguments.size());
            for(size_t i=0;i<arguments.size();++i){
                items.push_back(arguments[i]);
            }
            return make_list(items);
        });
        //pair?：判断是不是Pair
        install("pair?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"pair?");
            return make_boolean(is_pair(arguments[0]));
        });
        //null?：判断是不是nil
        install("null?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"null?");
            return make_boolean(is_nil(arguments[0]));
        });
        //list?：判断是否为proper-list
        install("list?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"list?");
            Datum current=arguments[0];
            while(is_pair(current)){
                current=cdr_of(current);
            }
            return make_boolean(is_nil(current));
        });
        //not：只有#f为假，其他都是真
        install("not",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"not");
            return make_boolean(!is_true(arguments[0]));
        });
        //boolean?：判断是不是布尔值
        install("boolean?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"boolean?");
            return make_boolean(arguments[0].getType()==Datum_Type::D_Boolean);
        });
        //number?：整数和有理性都算数字
        install("number?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"number?");
            return make_boolean(is_number(arguments[0]));
        });
        //symbol?：判断类型是否为symbol
        install("symbol?",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"symbol?");
            return make_boolean(arguments[0].getType()==Datum_Type::D_Symbol);
        });
        //eq?
        //若两个token类型均为integer/boolean/symbol，判断值是否相同并返回
        //若两个token类型均为其它，只有二者为同一个对象时才返回true
        install("eq?",[](const Arguments& arguments)->Datum{
            expect(arguments,2,"eq?");
            const Datum& a=arguments[0];
            const Datum& b=arguments[1];
            if(a.base.get()==b.base.get()){
                return make_boolean(true);
            }
            if(a.getType()==Datum_Type::D_Integer&&b.getType()==Datum_Type::D_Integer){
                return make_boolean(as<IntegerDatum>(a)->value==as<IntegerDatum>(b)->value);
            }
            if(a.getType()==Datum_Type::D_Boolean&&b.getType()==Datum_Type::D_Boolean){
                return make_boolean(as<BooleanDatum>(a)->value==as<BooleanDatum>(b)->value);
            }
            if(a.getType()==Datum_Type::D_Symbol&&b.getType()==Datum_Type::D_Symbol){
                return make_boolean(symbol_text(a)==symbol_text(b));
            }
            return make_boolean(false);
        });
        //equal?：结构和内容都相同才返回true
        install("equal?",[](const Arguments& arguments)->Datum{
            expect(arguments,2,"equal?");
            return make_boolean(datum_equal(arguments[0],arguments[1]));
        });
        //write：按可读表示输出，不换行，返回Void
        install("write",[](const Arguments& arguments)->Datum{
            expect(arguments,1,"write");
            arguments[0].base->write(std::cout);
            return make_void();
        });
        //newline：输出一个换行，返回Void
        install("newline",[](const Arguments& arguments)->Datum{
            expect(arguments,0,"newline");
            std::cout<<'\n';
            return make_void();
        });
        return environment;
    }
}
