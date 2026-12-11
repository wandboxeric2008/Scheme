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
    ASTNodeBase* ASTNode::operator->() const{return (root.get());}
    ASTNodeBase& ASTNode::operator*() const{return (*root);}
    ASTNodeBase* ASTNode::get() const{return (root.get());}
}

namespace{
    using namespace Datum_Utility;
    using namespace Frame;
    using namespace Evaluator;

    //语法形状不对时统一从这里抛
    [[noreturn]] void bad(const std::string& message){
        throw SchemeException::Incorrect_Form(message);
    }

    //把datum拆成proper list，拆不开就说明这个特殊形式的形状不对
    std::vector<Datum> require_list(const Datum& datum,const char* form){
        std::vector<Datum> items;
        if(!list_to_vector(datum,items)){
            bad(std::string(form)+": expected a proper list");
        }
        return (items);
    }

    //字面量：数字、字符串、字符、布尔、空表，以及quote后面的东西
    //这些节点的值在分析阶段就定下来了，求值时原样返回
    class LiteralNode:public AST::ASTNodeBase{
        Datum value_;
    public:
        explicit LiteralNode(Datum value):value_(std::move(value)){}
        EvalResult eval(Env&,bool) const override{return (EvalResult(value_));}
    };

    //变量引用：只存词法地址，不存名字
    //真正取值要等到求值阶段，按(depth,index)到运行时环境里拿。
    //名字只用来报错：正常路径下地址不会越界，越界说明运行时环境被写乱了，
    //这时抛出带名字的错误，比"no such slot"好查得多
    class VariableNode:public AST::ASTNodeBase{
        std::string name_;
        int depth_;
        int index_;
    public:
        VariableNode(std::string name,int depth,int index)
            :name_(std::move(name)),depth_(depth),index_(index){}
        EvalResult eval(Env& environment,bool) const override{
            try{
                return (EvalResult(environment.get(depth_,index_)));
            }
            catch(const std::exception&){
                throw SchemeException::Evaluator_Error("unbound variable: "+name_);
            }
        }
    };

    //(if test yes no)
    //只会求值被选中的那个分支：test为真时alternative_根本不碰，反之consequent_不碰，
    //所以 (if #f (/ 1 0) 2) 不会触发除零。
    //没写else时返回Void，(if #f 1) 在交互里什么都不打印，也不会被当成#f。
    //分支带着tail_position往下传，所以 (if c (f x) (g y)) 里两个调用都是尾调用
    class IfNode:public AST::ASTNodeBase{
        AST::ASTNode test_;
        AST::ASTNode consequent_;
        std::optional<AST::ASTNode> alternative_;
    public:
        IfNode(AST::ASTNode test,AST::ASTNode consequent,std::optional<AST::ASTNode> alternative)
            :test_(std::move(test)),consequent_(std::move(consequent)),alternative_(std::move(alternative)){}
        EvalResult eval(Env& environment,bool tail_position) const override{
            const Datum test=evaluate(*test_.get(),environment,false);
            if(is_true(test)){
                return (consequent_->eval(environment,tail_position));
            }
            if(alternative_){
                return ((*alternative_)->eval(environment,tail_position));
            }
            return (EvalResult(make_void()));
        }
    };

    //(begin e1 e2 ...)
    //前面的表达式只要副作用，最后一个是整个begin的值。
    //空的 (begin) 在分析阶段就被拒绝了，所以这里body_至少有一项。
    //最后一项带着尾位置标记，所以 (begin ... (f x)) 里的调用仍然是尾调用；
    //前面的项一律按非尾位置求值，它们的返回值直接丢掉
    class BeginNode:public AST::ASTNodeBase{
        std::vector<AST::ASTNode> body_;
    public:
        explicit BeginNode(std::vector<AST::ASTNode> body):body_(std::move(body)){}
        EvalResult eval(Env& environment,bool tail_position) const override{
            for(size_t i=0;i+1<body_.size();++i){
                evaluate(*body_[i].get(),environment,false);
            }
            return (body_.back()->eval(environment,tail_position));
        }
    };

    //(define x e)：只在顶层出现
    //槽位号是分析阶段就分配好的，求值时必须在同一个位置追加，
    //否则后面所有顶层定义都会错位，所以这里先用size()核对一次。
    //顺序也很关键：先占位再求值，初始化式里才能递归引用自己
    //（(define (f n) (f (- n 1))) 的函数体在分析时就要能解析到f），
    //而且万一求值抛异常，运行时也不会少一个槽位
    class DefineNode:public AST::ASTNodeBase{
        std::string name_;
        int index_;
        AST::ASTNode value_;
    public:
        DefineNode(std::string name,int index,AST::ASTNode value)
            :name_(std::move(name)),index_(index),value_(std::move(value)){}
        EvalResult eval(Env& environment,bool) const override{
            if((int)environment.size()!=index_){
                throw SchemeException::Evaluator_Error("global environment is out of sync while defining "+name_);
            }
            //先占位再求值：初始化式里可能递归引用自己，
            //而且万一求值抛异常，运行时环境的槽位也不会和编译期错开
            environment.add(make_void());
            const Datum value=evaluate(*value_.get(),environment,false);
            environment.set(0,index_,value);
            return (EvalResult(make_void()));
        }
    };

    //(set! x e)：只改已经存在的绑定，返回Void
    //depth_可能不是0：闭包里改外层变量时，地址指向外层那一帧，
    //这正是计数器闭包能动同一个n的原因。
    //赋值表达式先求值再写回，所以 (set! x (+ x 1)) 用的是旧的x
    class SetNode:public AST::ASTNodeBase{
        std::string name_;
        int depth_;
        int index_;
        AST::ASTNode value_;
    public:
        SetNode(std::string name,int depth,int index,AST::ASTNode value)
            :name_(std::move(name)),depth_(depth),index_(index),value_(std::move(value)){}
        EvalResult eval(Env& environment,bool) const override{
            const Datum value=evaluate(*value_.get(),environment,false);
            try{
                environment.set(depth_,index_,value);
            }
            catch(const std::exception&){
                throw SchemeException::Evaluator_Error("set!: unbound variable "+name_);
            }
            return (EvalResult(make_void()));
        }
    };

    //(lambda (x y . rest) body ...)
    //求值这一步只负责把参数表和body包成闭包，并捕获当前环境。
    //parameters_的顺序就是CompileEnv::add的顺序，rest_永远排在最后，
    //运行时ClosureProcedure::apply按同样的顺序往新帧里放值，下标才对得上。
    //shared_from_this是为了让闭包返回以后环境还活着：
    //(define (make-counter n) (lambda () (set! n (+ n 1)) n)) 里那个n就靠这个活下来
    class LambdaNode:public AST::ASTNodeBase{
        std::vector<std::string> parameters_;
        std::optional<std::string> rest_;
        std::vector<AST::ASTNode> body_;
    public:
        LambdaNode(std::vector<std::string> parameters,std::optional<std::string> rest,std::vector<AST::ASTNode> body)
            :parameters_(std::move(parameters)),rest_(std::move(rest)),body_(std::move(body)){}
        EvalResult eval(Env& environment,bool) const override{
            return (EvalResult(Datum(std::make_shared<ClosureProcedure>(parameters_,rest_,body_,environment.shared_from_this()))));
        }
    };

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
                return (EvalResult::tail_call(procedure,std::vector<Datum>(arguments.begin(),arguments.end()),environment.shared_from_this()));
            }
            return (EvalResult(Evaluator::apply(procedure,arguments,environment)));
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
            return (std::find(root->local_vars.begin(),root->local_vars.end(),name)!=root->local_vars.end());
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
                return (AST::ASTNode(new DefineNode(name,slot.second,std::move(value))));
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
            return (AST::ASTNode(new LambdaNode(std::move(parameters),std::move(rest),std::move(body))));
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
                    return (AST::ASTNode(new LiteralNode(datum)));
                }
                case Datum_Type::D_Symbol:{
                    const std::string& name=symbol_text(datum);
                    const std::pair<int,int> address=environment.resolve(name);
                    if(address.first<0){
                        bad("unbound variable: "+name);
                    }
                    return (AST::ASTNode(new VariableNode(name,address.first,address.second)));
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
            return (analyze_atom(datum,environment));
        }

        const Datum head=car_of(datum);
        if(head.getType()==Datum_Type::D_Symbol){
            const std::string& keyword=symbol_text(head);

            if(keyword=="quote"){
                const std::vector<Datum> items=require_list(datum,"quote");
                if(items.size()!=2){
                    bad("quote takes exactly one datum");
                }
                return (AST::ASTNode(new LiteralNode(items[1])));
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
                return (AST::ASTNode(new IfNode(std::move(test),std::move(consequent),std::move(alternative))));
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
                return (AST::ASTNode(new BeginNode(std::move(body))));
            }
            if(keyword=="define"){
                return (analyze_define(require_list(datum,"define"),environment));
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
                return (AST::ASTNode(new SetNode(name,address.first,address.second,analyze(items[2],environment))));
            }
            if(keyword=="lambda"){
                return (analyze_lambda(require_list(datum,"lambda"),environment));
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
        return (AST::ASTNode(new ApplyNode(std::move(procedure),std::move(arguments))));
    }
}
