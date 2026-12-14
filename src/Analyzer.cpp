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
        int depth_;//相对于当前环境的depth
        int index_;//相对于当前环境的index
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
                //顶层begin中途出错时，后面没执行到的define已在分析期占了槽位，
                //运行时先把缺失的槽位补成void，避免后续define全部错位
                while((int)environment.size()<index_){
                    environment.add(make_void());
                }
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
    //(operator operand ...)
    class ApplyNode:public AST::ASTNodeBase{
        private:
            AST::ASTNode procedure_;//operator
            std::vector<AST::ASTNode> arguments_;//operands
        public:
            ApplyNode(AST::ASTNode procedure,std::vector<AST::ASTNode> arguments):procedure_(std::move(procedure)),arguments_(std::move(arguments)){}
            //求值并返回
            //若此过程/函数处于尾位置，返回tailcall
            EvalResult eval(Env& environment,bool tail_position) const override{
            //先求operator，再从左到右求各个操作数，最后调用
            //如果这个调用处在尾位置，就不在这里真正调用，返回TailCall
                const Datum procedure=evaluate(*procedure_.get(),environment,false);//过程/函数
                const size_t count=arguments_.size();//参数个数
                //实参少的时候直接用栈上的数组，避免每次调用都分配一个vector
                //超过4个，就把所有参数（包括前4个）都放到vector里
                Datum inline_arguments[4];//不多于4个参数时存在这里
                std::vector<Datum> heap_arguments;//多于4个参数时存在这里
                const Datum* data=inline_arguments;//存参数的原生数组/vector的首地址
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
                    //如果是尾调用，要返回tailcall和所有实参
                    //这里必须复制一份实参std::vector<Datum>(arguments.begin(),arguments.end())
                    //因为如果直接传arguments的话，return后它指向的对象生命周期结束，tail_call就错误了
                    //所以创建了一个新的vector<Datum>
                    return EvalResult::tail_call(procedure,std::vector<Datum>(arguments.begin(),arguments.end()),environment.shared_from_this());
                }
                return EvalResult(Evaluator::apply(procedure,arguments,environment));
            }
    };
}
namespace Analyzer{
    //【dsh】analyze_form 的前向声明：它定义在本文件靠后的位置，
    //【dsh】但 analyze_define / analyze_lambda 要递归调用它
    static AST::ASTNode analyze_form(const Datum_Utility::Datum&,Frame::CompileEnv&,bool);
    namespace{
        //在全局查名字，判断name是否被重定义（相当于判断name是否已存在）
        bool global_has(const Frame::CompileEnv& environment,const std::string& name){
            const Frame::CompileEnv* root=&environment;
            while(root->parent){
                //循环走到全局
                root=root->parent;
            }
            return std::find(root->local_vars.begin(),root->local_vars.end(),name)!=root->local_vars.end();
        }
        //改写：(define (f x) body ...) → (define f (lambda (x) body ...))并返回节点
        AST::ASTNode analyze_define(const std::vector<Datum>& items,Frame::CompileEnv& environment,bool top_level){
        //检查顺序：确认在顶层、确认不缺少参数、查重定义
        //均通过，才分配槽位
        //注意：查重定义必须在分配槽位之前。如果先分配槽位，那么查重定义时一定为报错
            //【dsh】top_level 判断的是“语法上的顶层位置”，而不是环境是否全局：
            //【dsh】只有程序最外层和顶层 begin 的子式才为 true，if 分支、实参、函数体等一律 false。
            //【dsh】否则分析期占槽位、运行期可能不执行，编译环境与运行环境会错位
            if(!top_level){
                bad("define is only allowed at the top level");
            }
            if(items.size()<3){
                bad("define needs a name and a value");
            }
            std::string name;
            Datum value_datum=make_nil();
            if(items[1].getType()==Datum_Type::D_Symbol){
                //输入为：define <symbol> ...
                //检查参数数量，=3就按格式存下来，否则报错
                if(items.size()!=3){
                    bad("(define name value) takes exactly two operands");
                }
                name=symbol_text(items[1]);
                value_datum=items[2];
            }
            else if(items[1].getType()==Datum_Type::D_Pair){
                //输入为：define pair<a,b> ...
                //检查：a必须为<symbol>，否则报错退出
                //改写define pair<a,b> ... → define a (lambda b ...) → define a pair<lambda,pair<b,...>>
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
                //其余形式均非法，报错退出
                bad("define: invalid definition target");
            }
            //重定义不允许，报错退出
            if(global_has(environment,name)){
                throw SchemeException::Double_Definition("duplicate definition: "+name);
            }
            //截至这里，所有合法形式均统一存入：name(函数名)和value_datum(函数体)
            //先分配槽位，然后初始化分析，分析成功就存为节点；分析失败就撤销槽位
            const std::pair<int,int> slot=environment.add(name);
            try{
                //【dsh】初始化式不是顶层位置：里面的 define 必须被拒绝
                AST::ASTNode value=analyze_form(value_datum,environment,false);
                return AST::ASTNode(new DefineNode(name,slot.second,std::move(value)));
            }
            catch(...){
                environment.remove_last();
                throw;
            }
        }
        //解析(lambda formals body ...)并返回节点
        AST::ASTNode analyze_lambda(const std::vector<Datum>& items,Frame::CompileEnv& environment){
        //formals有三种
        //- ()、(x)、(x y)、(x y z)、(a b c d)等
        //- (x . rest)、(x y . rest)、(x y z . rest)等
        //- rest/args
            //先检查参数个数
            if(items.size()<3){
                bad("lambda needs a parameter list and at least one body expression");
            }
            const Datum formals=items[1];
            std::vector<std::string> parameters;//参数
            std::optional<std::string> rest;//formals有rest/args就存在(但仍可能为空)，否则为nullopt
            std::unordered_set<std::string> seen;//记录扫过的名字，检查重名
            //注意：rest和(x)的区别在于前者是symbol，后者是pair<x,nil>
            //因此如果formals类型为symbol，说明一定是第三种，直接给rest
            if(formals.getType()==Datum_Type::D_Symbol){
                rest=symbol_text(formals);
            }
            //若formals类型为pair或nil，就是前两种
            //沿cdr扫，扫到symbol类型就是第二种，扫到空表就是第一种，扫到别的东西就报错退出
            //边扫边检查，有变量名类型不是symbol或有重名则报错退出
            else if(formals.getType()==Datum_Type::D_Pair||formals.getType()==Datum_Type::D_NIL){
                Datum current=formals;
                while(current.getType()==Datum_Type::D_Pair){
                    const Datum parameter=car_of(current);
                    //检查名字类型为symbol
                    if(parameter.getType()!=Datum_Type::D_Symbol){
                        bad("lambda: a parameter must be a symbol");
                    }
                    const std::string name=symbol_text(parameter);
                    //insert返回pair<it指向它的迭代器,bool是否本就存在>
                    if(!seen.insert(name).second){
                        //second=false说明重名，报错退出
                        bad("lambda: duplicate parameter "+name);
                    }
                    //检查通过，进入cdr准备扫下一层
                    parameters.push_back(name);
                    current=cdr_of(current);
                }
                if(current.getType()==Datum_Type::D_Symbol){
                    //那就是rest，只要不重名就记录
                    const std::string name=symbol_text(current);
                    if(!seen.insert(name).second){
                        bad("lambda: duplicate rest parameter "+name);
                    }
                    rest=name;
                }
                else if(!is_nil(current)){
                    //最后一个元素不是symbol就必须是nil，否则报错退出
                    bad("lambda: malformed parameter list");
                }
            }
            //若formals类型为其它，一定错，报错退出
            else{
                bad("lambda: malformed parameter list");
            }
            //子环境里，参数按声明顺序占槽位，rest排在最后
            //运行时ClosureProcedure::apply也按同样顺序add，保证能够对应
            Frame::CompileEnv child(&environment,{});
            for(const auto& parameter:parameters){
                child.add(parameter);
            }
            if(rest){
                child.add(*rest);
            }
            std::vector<AST::ASTNode> body;//函数体/过程体
            //提前开好位置
            body.reserve(items.size()-2);
            for(size_t i=2;i<items.size();++i){
                //【dsh】函数体不是顶层位置：即使不传 false，子环境的 is_global 也会拦下 define，这里传 false 让报错更早
                body.push_back(analyze_form(items[i],child,false));
            }
            return AST::ASTNode(new LambdaNode(std::move(parameters),std::move(rest),std::move(body)));
        }
        //将datum变成节点并返回
        AST::ASTNode analyze_atom(const Datum& datum,Frame::CompileEnv& environment){
        //非symbol类型的datum直接包装并返回
        //symbol → 绑定其槽位并返回
        //槽位不存在的变量直接报错退出
            switch(datum.getType()){
                case Datum_Type::D_Boolean:
                case Datum_Type::D_Integer:
                case Datum_Type::D_Rational:
                case Datum_Type::D_Character:
                case Datum_Type::D_String:{
                    return AST::ASTNode(new LiteralNode(datum));
                }
                case Datum_Type::D_NIL:{
                    bad("nil literal is not an expression");
                }
                case Datum_Type::D_Symbol:{
                    const std::string& name=symbol_text(datum);
                    const std::pair<int,int> address=environment.resolve(name);
                    if(address.first<0){
                        //address={-1,-1}，表示变量不存在，报错退出
                        bad("unbound variable: "+name);
                    }
                    return AST::ASTNode(new VariableNode(name,address.first,address.second));
                }
                default:{
                    //其他类型不能出现，出现说明结构非法，报错退出
                    bad("this datum cannot be used as an expression");
                }
            }
        }
    }
    //将datum变成AST返回
    //【dsh】top_level 只在程序最外层（公共入口 analyze）和顶层 begin 的子式里为 true，
    //【dsh】其余位置（if、set! 的值、应用的过程与实参）一律传 false
    AST::ASTNode analyze_form(const Datum_Utility::Datum& datum,Frame::CompileEnv& environment,bool top_level){
        //非pair类型，直接调用analyze_atom
        if(datum.getType()!=Datum_Type::D_Pair){
            return analyze_atom(datum,environment);
        }
        //pair类型，根据第一个元素决定如何处理
        const Datum head=car_of(datum);
        if(head.getType()==Datum_Type::D_Symbol){
            //先检查格式（如果有要求的话）：参数、类型等
            //然后返回对应类型的节点
            const std::string& keyword=symbol_text(head);
            if(keyword=="quote"){
                //格式：quote sth
                //返回字面量节点
                const std::vector<Datum> items=require_list(datum,"quote");
                if(items.size()!=2){
                    
                    bad("quote takes exactly one datum");
                }
                return AST::ASTNode(new LiteralNode(items[1]));
            }
            if(keyword=="if"){
                //格式：if test consequent (可有可无)alternative
                //返回if节点
                const std::vector<Datum> items=require_list(datum,"if");
                if(items.size()!=3&&items.size()!=4){
                    bad("if takes a test, a consequent and an optional alternative");
                }
                //【dsh】if 的三个位置都不是顶层：test/consequent/alternative 里的 define 必须被拒绝
                AST::ASTNode test=analyze_form(items[1],environment,false);
                AST::ASTNode consequent=analyze_form(items[2],environment,false);
                std::optional<AST::ASTNode> alternative;
                if(items.size()==4){
                    alternative=analyze_form(items[3],environment,false);
                }
                return AST::ASTNode(new IfNode(std::move(test),std::move(consequent),std::move(alternative)));
            }
            if(keyword=="begin"){
                //格式：begin sth ...
                //返回begin节点
                const std::vector<Datum> items=require_list(datum,"begin");
                if(items.size()<2){
                    bad("begin needs at least one expression");
                }
                std::vector<AST::ASTNode> body;
                body.reserve(items.size()-1);
                for(size_t i=1;i<items.size();++i){
                    //【dsh】顶层 begin 允许内部 define（R5RS 语义），所以把 top_level 原样传下去
                    body.push_back(analyze_form(items[i],environment,top_level));
                }
                return AST::ASTNode(new BeginNode(std::move(body)));
            }
            if(keyword=="define"){
                //调用现成的函数处理
                //【dsh】define 是否合法由 analyze_define 根据 top_level 判断
                return analyze_define(require_list(datum,"define"),environment,top_level);
            }
            if(keyword=="set!"){
                //set! <symbol> newvalue
                //返回set节点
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
                //【dsh】set! 的赋值表达式不是顶层位置
                return AST::ASTNode(new SetNode(name,address.first,address.second,analyze_form(items[2],environment,false)));
            }
            if(keyword=="lambda"){
                //调用现成函数处理
                return analyze_lambda(require_list(datum,"lambda"),environment);
            }
        }
        //剩下pair都当作过程调用来处理，头可以是任意表达式
        //格式：<函数> <参数>
        const std::vector<Datum> items=require_list(datum,"application");//将datum(pair) → vector<datum>
        //【dsh】过程位置与实参都不是顶层位置：(f (define x 1)) 必须被拒绝
        AST::ASTNode procedure=analyze_form(items[0],environment,false);//<函数>
        std::vector<AST::ASTNode> arguments;//<参数>
        arguments.reserve(items.size()-1);
        for(size_t i=1;i<items.size();++i){
            arguments.push_back(analyze_form(items[i],environment,false));
        }
        //返回过程调用节点
        return AST::ASTNode(new ApplyNode(std::move(procedure),std::move(arguments)));
    }
    //【dsh】公共入口：每个顶层 datum 都从 top_level=true 开始分析
    AST::ASTNode analyze(const Datum_Utility::Datum& datum,Frame::CompileEnv& environment){
        const auto before=environment.local_vars.size();
        try{
            return analyze_form(datum,environment,true);
        }
        catch(...){
            //保证一条顶层表达式分析失败时，撤销此次分析产生的所有新绑定
            environment.local_vars.resize(before);
            throw;
        }
    }
}
