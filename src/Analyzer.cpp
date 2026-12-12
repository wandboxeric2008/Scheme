#include"Analyzer.h"
#include"DatumUtil.h"
#include"Exception.h"
#include<algorithm>
#include<optional>
#include<string>
#include<unordered_set>
#include<utility>
#include<vector>

namespace AST{
    ASTNode::ASTNode(ASTNodeBase* value):root(value){}
    ASTNode::ASTNode(std::shared_ptr<ASTNodeBase> value):root(std::move(value)){}
    //返回指向AST节点的裸指针
    ASTNodeBase* ASTNode::operator->() const{
        return root.get();
    }
    //返回AST节点
    ASTNodeBase& ASTNode::operator*() const{
        return *root;
    }
    //返回指向AST节点的裸指针
    ASTNodeBase* ASTNode::get() const{
        return root.get();
    }
}
namespace{
    using namespace Datum_Utility;
    using namespace Frame;
    using namespace Evaluator;
    //语法形状不对时统一从这里报错
    [[noreturn]] void bad(const std::string& message){
        throw SchemeException::Incorrect_Form(message);
    }
    //把datum拆成proper-list，拆不开则报错退出
    std::vector<Datum> require_list(const Datum& datum,const char* form){
        std::vector<Datum> items;
        if(!list_to_vector(datum,items)){
            bad(std::string(form)+": expected a proper list");
        }
        return items;
    }
    //一个字面量
    //字面量包括：integer/rational、character、boolean、空表、quote后面的东西
    class LiteralNode:public AST::ASTNodeBase{
        private:
            Datum value_;//token封装
        public:
            //根据token封装value构造一个字面量
            explicit LiteralNode(Datum value):value_(std::move(value)){}
            //返回token封装
            EvalResult eval(Env&,bool) const override{
                return EvalResult(value_);
            }
    };
    //变量与值
    class VariableNode:public AST::ASTNodeBase{
        std::string name_;//变量名
        int depth_;//先对于当前环境的depth
        int index_;//先对于当前环境的index
    public:
        VariableNode(std::string name,int depth,int index):name_(std::move(name)),depth_(depth),index_(index){}
        //尝试查找变量的值，找不着就报错退出
        EvalResult eval(Env& environment,bool) const override{
            try{
                return EvalResult(environment.get(depth_,index_));
            }
            catch(const std::exception&){
                throw SchemeException::Evaluator_Error("unbound variable: "+name_);
            }
        }
    };
    //(if test yes no)的封装
    class IfNode:public AST::ASTNodeBase{
        private:
            AST::ASTNode test_;//条件
            AST::ASTNode consequent_;//条件为真时执行的AST节点
            std::optional<AST::ASTNode> alternative_;//条件为假时执行的AST节点
        public:
            IfNode(AST::ASTNode test,AST::ASTNode consequent,std::optional<AST::ASTNode> alternative):test_(std::move(test)),consequent_(std::move(consequent)),alternative_(std::move(alternative)){}
            //根据if条件真假，返回对应的AST节点
            //若if没有else分支，返回void
            EvalResult eval(Env& environment,bool tail_position) const override{
                const Datum test=evaluate(*test_.get(),environment,false);
                if(is_true(test)){
                    return consequent_->eval(environment,tail_position);
                }
                if(alternative_){
                    return (*alternative_)->eval(environment,tail_position);
                }
                return EvalResult(make_void());
            }
    };
    //(begin a1 a2 ...)
    //空的begin已在分析阶段被拒绝
    class BeginNode:public AST::ASTNodeBase{
        std::vector<AST::ASTNode> body_;//按照顺序存着begin的AST节点
    public:
        explicit BeginNode(std::vector<AST::ASTNode> body):body_(std::move(body)){}
        //按照begin列表顺序一个个计算求值，返回最后一个的值
        EvalResult eval(Env& environment,bool tail_position) const override{
            for(size_t i=0;i+1<body_.size();i++){
                evaluate(*body_[i].get(),environment,false);
            }
            return body_.back()->eval(environment,tail_position);
        }
    };
    //(define x e)
    //只允许在顶层出现
    class DefineNode:public AST::ASTNodeBase{
        private:
            std::string name_;//变量名
            int index_;//全局环境的词法地址槽位数
            AST::ASTNode value_;//定义内容（一个AST节点）
        public:
            DefineNode(std::string name,int index,AST::ASTNode value):name_(std::move(name)),index_(index),value_(std::move(value)){}
            //执行定义过程，并返回void
            EvalResult eval(Env& environment,bool) const override{
                //变量数量不一致则报错
                if((int)environment.size()!=index_){
                    throw SchemeException::Evaluator_Error("global environment is out of sync while defining "+name_);
                }
                //先占位再求值，因为初始化式中可能递归引用自己
                //而且万一求值异常，槽位也已创建，不会错位造成事故
                environment.add(make_void());
                const Datum value=evaluate(*value_.get(),environment,false);
                environment.set(0,index_,value);
                return EvalResult(make_void());
            }
    };
    //(set! x e)
    //只改已经存在的绑定
    class SetNode:public AST::ASTNodeBase{
        std::string name_;//变量名
        int depth_;
        int index_;
        AST::ASTNode value_;//要新绑定的值
    public:
        SetNode(std::string name,int depth,int index,AST::ASTNode value):name_(std::move(name)),depth_(depth),index_(index),value_(std::move(value)){}
        //执行修改该变量的值，并返回void
        EvalResult eval(Env& environment,bool) const override{
            const Datum value=evaluate(*value_.get(),environment,false);
            try{
                environment.set(depth_,index_,value);
            }
            catch(const std::exception&){
                throw SchemeException::Evaluator_Error("set!: unbound variable "+name_);
            }
            return EvalResult(make_void());
        }
    };
    //(lambda (x y . rest) body ...)
    //注意：lambda不仅包含了一个匿名过程/函数，也捕获了其当前的环境
    class LambdaNode:public AST::ASTNodeBase{
        private:
            std::vector<std::string> parameters_;//固定参数列表
            std::optional<std::string> rest_;//剩余参数列表
            std::vector<AST::ASTNode> body_;//函数体
        public:
            LambdaNode(std::vector<std::string> parameters,std::optional<std::string> rest,std::vector<AST::ASTNode> body):parameters_(std::move(parameters)),rest_(std::move(rest)),body_(std::move(body)){}
            //返回一个lambda对应闭包的封装
            EvalResult eval(Env& environment,bool) const override{
                return EvalResult(Datum(std::make_shared<ClosureProcedure>(parameters_,rest_,body_,environment.shared_from_this())));
            }
    };

    //？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？？
    //(operator operand ...)
    //operator本身可以是任意表达式，例如 ((if #t + -) 3 4)，
    //所以先求operator，再从左到右求各个操作数，最后调用。
    //如果这个调用处在尾位置，就不在这里真正调用，而是把TailCall交回去，
    //由Evaluator的蹦床继续分派，这样尾递归不会消耗C++栈。
    //非尾位置走Arguments视图，实参不复制；尾位置要把实参交给上层，才复制一份vector
    class ApplyNode:public AST::ASTNodeBase{
        AST::ASTNode procedure_;
        std::vector<AST::ASTNode> arguments_;
    public:
        ApplyNode(AST::ASTNode procedure,std::vector<AST::ASTNode> arguments)
            :procedure_(std::move(procedure)),arguments_(std::move(arguments)){}
        EvalResult eval(Env& environment,bool tail_position) const override{
            const Datum procedure=evaluate(*procedure_.get(),environment,false);
            const size_t count=arguments_.size();
            //实参少的时候直接用栈上的数组，避免每次调用都分配一个vector；
            //超过4个才退回到vector
            Datum inline_arguments[4];
            std::vector<Datum> heap_arguments;
            const Datum* data=inline_arguments;
            if(count>4){
                heap_arguments.resize(count);
                data=heap_arguments.data();
            }
            for(size_t i=0;i<count;++i){
                if(count>4){
                    heap_arguments[i]=evaluate(*arguments_[i].get(),environment,false);
                }
                else{
                    inline_arguments[i]=evaluate(*arguments_[i].get(),environment,false);
                }
            }
            const Arguments arguments{data,count};
            if(tail_position){
                //尾调用要把实参交给上层，这里得复制一份自己持有
                return EvalResult::tail_call(procedure,std::vector<Datum>(arguments.begin(),arguments.end()),environment.shared_from_this());
            }
            return EvalResult(Evaluator::apply(procedure,arguments,environment));
        }
    };
}

namespace Analyzer{
    namespace{
        //在全局帧里查名字，用来判断顶层定义是否重名
        bool global_has(const Frame::CompileEnv& environment,const std::string& name){
            const Frame::CompileEnv* root=&environment;
            while(root->parent){
                root=root->parent;
            }
            return std::find(root->local_vars.begin(),root->local_vars.end(),name)!=root->local_vars.end();
        }

        //(define x  e) 和 (define (f x) body ...) 都走这里
        //后者先改写成 (define f (lambda (x) body ...))，后面就只剩一种情况。
        //检查顺序是有意的：先确认在顶层、再看形状、再查重名，最后才占槽位；
        //重名检查必须排在add之前，否则自己刚加的名字会把自己判成重复
        AST::ASTNode analyze_define(const std::vector<Datum>& items,Frame::CompileEnv& environment){
            if(!environment.is_global()){
                bad("define is only allowed at the top level");
            }
            if(items.size()<3){
                bad("define needs a name and a value");
            }

            std::string name;
            Datum value_datum=make_nil();
            if(items[1].getType()==Datum_Type::D_Symbol){
                if(items.size()!=3){
                    bad("(define name value) takes exactly two operands");
                }
                name=symbol_text(items[1]);
                value_datum=items[2];
            }
            else if(items[1].getType()==Datum_Type::D_Pair){
                const Datum target=items[1];
                if(car_of(target).getType()!=Datum_Type::D_Symbol){
                    bad("define: the procedure name must be a symbol");
                }
                name=symbol_text(car_of(target));
                std::vector<Datum> lambda_items;
                lambda_items.push_back(make_symbol("lambda"));
                lambda_items.push_back(cdr_of(target));
                for(size_t i=2;i<items.size();++i){
                    lambda_items.push_back(items[i]);
                }
                value_datum=make_list(lambda_items);
            }
            else{
                bad("define: invalid definition target");
            }

            if(global_has(environment,name)){
                throw SchemeException::Double_Definition("duplicate definition: "+name);
            }

            //先占位再分析初始化式，这样 (define (f n) (f ...)) 的函数体里能解析到f；
            //初始化式分析失败就把占位撤掉，保证槽位号不乱
            const std::pair<int,int> slot=environment.add(name);
            try{
                AST::ASTNode value=analyze(value_datum,environment);
                return AST::ASTNode(new DefineNode(name,slot.second,std::move(value)));
            }
            catch(...){
                environment.remove_last();
                throw;
            }
        }

        //(lambda formals body ...)
        //formals有三种形状：固定参数表 (x y)、带rest的点对 (x . rest)、纯rest args。
        //点对走while沿cdr扫，扫到符号就是rest参数，扫到空表就是纯固定参数，
        //扫到别的东西（数字、字符串）说明参数表本身写坏了。
        //重名参数在这里就拒绝；分析函数体时开一个子环境，参数按顺序占槽位
        AST::ASTNode analyze_lambda(const std::vector<Datum>& items,Frame::CompileEnv& environment){
            if(items.size()<3){
                bad("lambda needs a parameter list and at least one body expression");
            }

            const Datum formals=items[1];
            std::vector<std::string> parameters;
            std::optional<std::string> rest;
            std::unordered_set<std::string> seen;

            if(formals.getType()==Datum_Type::D_Symbol){
                rest=symbol_text(formals);
            }
            else if(formals.getType()==Datum_Type::D_Pair||formals.getType()==Datum_Type::D_NIL){
                Datum current=formals;
                while(current.getType()==Datum_Type::D_Pair){
                    const Datum parameter=car_of(current);
                    if(parameter.getType()!=Datum_Type::D_Symbol){
                        bad("lambda: a parameter must be a symbol");
                    }
                    const std::string name=symbol_text(parameter);
                    if(!seen.insert(name).second){
                        bad("lambda: duplicate parameter "+name);
                    }
                    parameters.push_back(name);
                    current=cdr_of(current);
                }
                if(current.getType()==Datum_Type::D_Symbol){
                    const std::string name=symbol_text(current);
                    if(!seen.insert(name).second){
                        bad("lambda: duplicate rest parameter "+name);
                    }
                    rest=name;
                }
                else if(!is_nil(current)){
                    bad("lambda: malformed parameter list");
                }
            }
            else{
                bad("lambda: malformed parameter list");
            }

            //子环境里参数按声明顺序占槽位，rest排在最后；
            //运行时ClosureProcedure::apply也按同样顺序add，下标才能对上
            Frame::CompileEnv child(&environment,{});
            for(const auto& parameter:parameters){
                child.add(parameter);
            }
            if(rest){
                child.add(*rest);
            }

            std::vector<AST::ASTNode> body;
            body.reserve(items.size()-2);
            for(size_t i=2;i<items.size();++i){
                body.push_back(analyze(items[i],child));
            }
            return AST::ASTNode(new LambdaNode(std::move(parameters),std::move(rest),std::move(body)));
        }

        //原子datum的分析：能当字面量的直接包起来，符号就解析成变量引用。
        //未绑定的变量在分析阶段就报错，而不是拖到求值时才炸：
        //这样 (lambda (x) undefined-name) 一被定义就会失败，错误位置更准。
        //过程、Void这些类型不会出现在源码里，真出现了说明datum构造错了
        AST::ASTNode analyze_atom(const Datum& datum,Frame::CompileEnv& environment){
            switch(datum.getType()){
                case Datum_Type::D_Boolean:
                case Datum_Type::D_Integer:
                case Datum_Type::D_Rational:
                case Datum_Type::D_Character:
                case Datum_Type::D_String:
                case Datum_Type::D_NIL:{
                    return AST::ASTNode(new LiteralNode(datum));
                }
                case Datum_Type::D_Symbol:{
                    const std::string& name=symbol_text(datum);
                    const std::pair<int,int> address=environment.resolve(name);
                    if(address.first<0){
                        bad("unbound variable: "+name);
                    }
                    return AST::ASTNode(new VariableNode(name,address.first,address.second));
                }
                default:{
                    bad("this datum cannot be used as an expression");
                }
            }
        }
    }

    //分析入口：datum进来，AST出去
    //pair先看头是不是特殊形式关键字，不是就按过程调用处理；
    //quote里的内容原样当字面量，不往下分析。
    //注意"头是符号但不是关键字"也走调用这条路：没有接入Expander时，
    //(let ((x 1)) x) 会被当成调用名为let的过程，于是报"未绑定变量let"，
    //这正是ANALYZER模式期望的行为
    AST::ASTNode analyze(const Datum_Utility::Datum& datum,Frame::CompileEnv& environment){
        if(datum.getType()!=Datum_Type::D_Pair){
            return analyze_atom(datum,environment);
        }

        const Datum head=car_of(datum);
        if(head.getType()==Datum_Type::D_Symbol){
            const std::string& keyword=symbol_text(head);

            if(keyword=="quote"){
                const std::vector<Datum> items=require_list(datum,"quote");
                if(items.size()!=2){
                    bad("quote takes exactly one datum");
                }
                return AST::ASTNode(new LiteralNode(items[1]));
            }
            if(keyword=="if"){
                const std::vector<Datum> items=require_list(datum,"if");
                if(items.size()!=3&&items.size()!=4){
                    bad("if takes a test, a consequent and an optional alternative");
                }
                AST::ASTNode test=analyze(items[1],environment);
                AST::ASTNode consequent=analyze(items[2],environment);
                std::optional<AST::ASTNode> alternative;
                if(items.size()==4){
                    alternative=analyze(items[3],environment);
                }
                return AST::ASTNode(new IfNode(std::move(test),std::move(consequent),std::move(alternative)));
            }
            if(keyword=="begin"){
                const std::vector<Datum> items=require_list(datum,"begin");
                if(items.size()<2){
                    bad("begin needs at least one expression");
                }
                std::vector<AST::ASTNode> body;
                body.reserve(items.size()-1);
                for(size_t i=1;i<items.size();++i){
                    body.push_back(analyze(items[i],environment));
                }
                return AST::ASTNode(new BeginNode(std::move(body)));
            }
            if(keyword=="define"){
                return analyze_define(require_list(datum,"define"),environment);
            }
            if(keyword=="set!"){
                const std::vector<Datum> items=require_list(datum,"set!");
                if(items.size()!=3){
                    bad("set! takes a variable and a value");
                }
                if(items[1].getType()!=Datum_Type::D_Symbol){
                    bad("set!: the target must be a variable");
                }
                const std::string name=symbol_text(items[1]);
                const std::pair<int,int> address=environment.resolve(name);
                if(address.first<0){
                    bad("set!: unbound variable "+name);
                }
                return AST::ASTNode(new SetNode(name,address.first,address.second,analyze(items[2],environment)));
            }
            if(keyword=="lambda"){
                return analyze_lambda(require_list(datum,"lambda"),environment);
            }
        }

        //剩下的都是过程调用，头也可以是任意表达式，例如 ((if #t + -) 3 4)
        const std::vector<Datum> items=require_list(datum,"application");
        AST::ASTNode procedure=analyze(items[0],environment);
        std::vector<AST::ASTNode> arguments;
        arguments.reserve(items.size()-1);
        for(size_t i=1;i<items.size();++i){
            arguments.push_back(analyze(items[i],environment));
        }
        return AST::ASTNode(new ApplyNode(std::move(procedure),std::move(arguments)));
    }
}
