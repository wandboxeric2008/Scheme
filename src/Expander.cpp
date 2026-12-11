#include"Expander.h"
#include"DatumUtil.h"
#include"Exception.h"

#include<functional>
#include<map>
#include<optional>
#include<set>
#include<string>
#include<unordered_map>
#include<utility>
#include<vector>

namespace Expander{
    namespace{
        using namespace Datum_Utility;

        //展开阶段的统一报错出口
        [[noreturn]] void bad(const std::string& message){
            throw SchemeException::Expander_Error(message);
        }

        //判断datum是不是指定名字的符号
        bool is_named(const Datum& datum,const std::string& name){
            return (datum.getType()==Datum_Type::D_Symbol&&symbol_text(datum)==name);
        }

        //省略号在模式里是个特殊标记，不是普通符号
        bool is_ellipsis(const Datum& datum){
            return (is_named(datum,"..."));
        }

        //一个模式变量的绑定
        //普通变量只用到value_；带省略号的变量用它下面每一项的绑定填items_，
        //sequence_就是用来区分"一个值"和"一串值"的。
        //例如 ((make-list item ...) (list item ...)) 匹配 (make-list 1 2 3) 时，
        //item 是 sequence_=true、items_ 有三个元素；嵌套省略号时 items_ 里放的
        //又是 sequence_ 为真的绑定，深度自然就对应省略号的层数
        struct Binding{
            Datum value_=make_nil();
            std::vector<Binding> items_;
            bool sequence_=false;
        };

        using Bindings=std::map<std::string,Binding>;

        //一条syntax-rules规则：左边是模式，右边是模板
        struct Rule{
            Datum pattern_;
            Datum templ_;
        };

        //一个宏：名字、字面量标识符表、若干条规则
        struct Macro{
            std::string name_;
            std::vector<std::string> literals_;
            std::vector<Rule> rules_;
        };

        //把列表拆成"元素序列+尾部"
        //dotted_为真表示它不是proper list，尾部不是空表，例如 (a . b)
        struct Sequence{
            std::vector<Datum> elements_;
            Datum tail_=make_nil();
            bool dotted_=false;
        };

        Sequence split_sequence(const Datum& datum){
            Sequence sequence;
            sequence.tail_=make_nil();
            Datum current=datum;
            while(current.getType()==Datum_Type::D_Pair){
                sequence.elements_.push_back(car_of(current));
                current=cdr_of(current);
            }
            sequence.tail_=current;
            sequence.dotted_=(current.getType()!=Datum_Type::D_NIL);
            return (sequence);
        }

        //按元素和尾部重新拼成列表
        Datum rebuild(const std::vector<Datum>& elements,const Datum& tail){
            return (make_list_with_tail(elements,tail));
        }

        //收集一段模式里出现的模式变量名，用来处理零次重复的情况。
        //为什么需要它：模式 (make-list item ...) 匹配 (make-list) 时一次都没重复，
        //如果只从"每次迭代的绑定"里收集变量，item 就完全不会出现在绑定表里，
        //模板里的 (list item ...) 再想数 item 有几项就会失败。
        //所以零次重复时也要给这些变量建一个空的序列绑定
        void collect_names(const Datum& pattern,const std::set<std::string>& variables,std::set<std::string>& out){
            if(pattern.getType()==Datum_Type::D_Symbol){
                const std::string name=symbol_text(pattern);
                if(variables.count(name)){
                    out.insert(name);
                }
                return;
            }
            if(pattern.getType()==Datum_Type::D_Pair){
                const Sequence sequence=split_sequence(pattern);
                for(const auto& element:sequence.elements_){
                    collect_names(element,variables,out);
                }
                if(sequence.dotted_){
                    collect_names(sequence.tail_,variables,out);
                }
            }
        }

        //模式匹配
        bool matches(const Datum& pattern,const Datum& form,Bindings& bindings,const std::set<std::string>& variables,const std::set<std::string>& literals);

        //按元素逐个匹配列表
        //index是模式走到第几个元素，position是输入走到第几个元素；
        //遇到省略号要决定重复几次，这里用"先贪心、失败再回溯"的办法，
        //因为后面的固定元素可能要求前面少重复几个。
        //例如模式 (a b ... c) 匹配 (1 2 3 4)：先把 b 贪心吃到 4，发现 c 没东西可吃，
        //再退回去让 b 少吃一个，直到 c 能对上为止。
        //回溯用的是局部拷贝 base，失败就走下一轮，所以不会把脏绑定留给调用者
        bool matches_sequence(const Sequence& pattern,const Sequence& form,size_t index,size_t position,Bindings& bindings,const std::set<std::string>& variables,const std::set<std::string>& literals){
            //模式元素走完了，剩下的输入必须能被模式尾部吃下
            if(index==pattern.elements_.size()){
                Datum rest=form.tail_;
                for(size_t i=form.elements_.size();i>position;--i){
                    rest=make_pair(form.elements_[i-1],rest);
                }
                if(pattern.dotted_){
                    return (matches(pattern.tail_,rest,bindings,variables,literals));
                }
                return (is_nil(rest));
            }

            const bool repeated=(index+1<pattern.elements_.size()&&is_ellipsis(pattern.elements_[index+1]));

            //普通元素：直接和当前输入匹配，然后两边各前进一格
            if(!repeated){
                if(position>=form.elements_.size()){
                    return (false);
                }
                if(!matches(pattern.elements_[index],form.elements_[position],bindings,variables,literals)){
                    return (false);
                }
                return (matches_sequence(pattern,form,index+1,position+1,bindings,variables,literals));
            }

            //带省略号的元素：重复次数从多到少试，第一个能走通的就接受
            const size_t maximum=form.elements_.size()-position;
            for(size_t count=maximum+1;count-->0;){
                Bindings base=bindings;
                std::vector<Bindings> iterations;
                iterations.reserve(count);
                bool okay=true;
                for(size_t i=0;i<count;++i){
                    Bindings one=base;
                    if(!matches(pattern.elements_[index],form.elements_[position+i],one,variables,literals)){
                        okay=false;
                        break;
                    }
                    iterations.push_back(std::move(one));
                }
                if(!okay){
                    continue;
                }

                //找出这次重复新绑定的变量，它们要合成一个序列
                std::set<std::string> fresh;
                for(const auto& iteration:iterations){
                    for(const auto& entry:iteration){
                        if(!base.count(entry.first)){
                            fresh.insert(entry.first);
                        }
                    }
                }

                //零次重复也要给子模式里的变量建一个空序列，
                //否则模板里的 (item ...) 算不出长度，像 (make-list) 这种用法就会失败
                std::set<std::string> repeated_variables;
                collect_names(pattern.elements_[index],variables,repeated_variables);
                for(const auto& name:repeated_variables){
                    if(base.count(name)||fresh.count(name)){
                        continue;
                    }
                    Binding empty;
                    empty.sequence_=true;
                    base[name]=std::move(empty);
                }

                //把每次迭代里同一个变量的绑定按顺序摞起来
                for(const auto& name:fresh){
                    Binding repeated_binding;
                    repeated_binding.sequence_=true;
                    for(const auto& iteration:iterations){
                        const auto found=iteration.find(name);
                        if(found==iteration.end()){
                            continue;
                        }
                        repeated_binding.items_.push_back(found->second);
                    }
                    base[name]=std::move(repeated_binding);
                }

                if(matches_sequence(pattern,form,index+2,position+count,base,variables,literals)){
                    bindings=std::move(base);
                    return (true);
                }
            }
            return (false);
        }

        //匹配一个模式
        //三种情况：模式变量、列表模式、常量
        //变量第一次出现就绑定，之后出现必须和已绑定的值结构相等；
        //字面量（含宏名本身）只按名字匹配；下划线匹配任何东西但不绑定
        bool matches(const Datum& pattern,const Datum& form,Bindings& bindings,const std::set<std::string>& variables,const std::set<std::string>& literals){
            if(pattern.getType()==Datum_Type::D_Symbol){
                const std::string name=symbol_text(pattern);
                if(name=="_"){
                    return (true);
                }
                if(literals.count(name)||!variables.count(name)){
                    return (is_named(form,name));
                }
                const auto found=bindings.find(name);
                if(found!=bindings.end()){
                    if(found->second.sequence_){
                        return (false);
                    }
                    return (datum_equal(found->second.value_,form));
                }
                Binding binding;
                binding.value_=form;
                bindings[name]=std::move(binding);
                return (true);
            }

            if(pattern.getType()==Datum_Type::D_Pair||pattern.getType()==Datum_Type::D_NIL){
                if(form.getType()!=Datum_Type::D_Pair&&form.getType()!=Datum_Type::D_NIL){
                    return (false);
                }
                const Sequence pattern_sequence=split_sequence(pattern);
                const Sequence form_sequence=split_sequence(form);
                return (matches_sequence(pattern_sequence,form_sequence,0,0,bindings,variables,literals));
            }

            return (datum_equal(pattern,form));
        }

        //扫一遍模式，把所有模式变量名收进来
        //下划线、省略号和字面量都不算变量
        std::set<std::string> collect_variables(const Datum& pattern,const std::set<std::string>& literals){
            std::set<std::string> variables;
            std::function<void(const Datum&)> walk=[&](const Datum& datum){
                if(datum.getType()==Datum_Type::D_Symbol){
                    const std::string name=symbol_text(datum);
                    if(name=="_"||name=="..."){
                        return;
                    }
                    if(literals.count(name)){
                        return;
                    }
                    variables.insert(name);
                    return;
                }
                if(datum.getType()==Datum_Type::D_Pair){
                    const Sequence sequence=split_sequence(datum);
                    for(const auto& element:sequence.elements_){
                        walk(element);
                    }
                    if(sequence.dotted_){
                        walk(sequence.tail_);
                    }
                }
            };
            walk(pattern);
            return (variables);
        }

        //模板展开
        //这些名字在模板里必须原样保留，否则展开出来的结果就不再是核心语法或派生形式
        bool is_keyword(const std::string& name){
            static const std::set<std::string> keywords={
                "quote","if","begin","define","set!","lambda","let","letrec",
                "cond","and","or","else","=>","define-syntax","syntax-rules",
                "unquote","unquote-splicing","quasiquote","..."};
            return (keywords.count(name)!=0);
        }

        //数一下模板里的省略号要展开几次
        //看这段模板里出现的模式变量，按当前下标走到底以后还剩几项；
        //几个变量给出的长度必须一致，否则模板就是写错了
        int repetition_count(const Datum& templ,const Bindings& bindings,const std::set<std::string>& variables,const std::vector<int>& indices){
            std::vector<int> counts;
            std::function<void(const Datum&)> walk=[&](const Datum& datum){
                if(datum.getType()==Datum_Type::D_Symbol){
                    const std::string name=symbol_text(datum);
                    if(!variables.count(name)){
                        return;
                    }
                    const auto found=bindings.find(name);
                    if(found==bindings.end()){
                        return;
                    }
                    const Binding* current=&found->second;
                    for(const int index:indices){
                        if(!current->sequence_||index>=(int)current->items_.size()){
                            return;
                        }
                        current=&current->items_[(size_t)index];
                    }
                    if(current->sequence_){
                        counts.push_back((int)current->items_.size());
                    }
                    return;
                }
                if(datum.getType()==Datum_Type::D_Pair){
                    const Sequence sequence=split_sequence(datum);
                    for(const auto& element:sequence.elements_){
                        walk(element);
                    }
                    if(sequence.dotted_){
                        walk(sequence.tail_);
                    }
                }
            };
            walk(templ);
            if(counts.empty()){
                bad("template ellipsis has no pattern variable to repeat");
            }
            for(const int count:counts){
                if(count!=counts[0]){
                    bad("template ellipsis repeats at inconsistent lengths");
                }
            }
            return (counts[0]);
        }

        //按绑定把模板实例化
        //indices记录当前处在第几层省略号里，模式变量按这个下标去绑定里取值；
        //模板里不是模式变量的标识符会被改成唯一内部名，这是卫生性的关键：
        //调用处的同名局部变量就不会被宏内部的绑定捕获。
        //细分四种符号：
        //  模式变量：按indices取，深度对不上直接报错（模板少写或多写了省略号）
        //  核心/派生关键字：原样保留，否则展开结果就不是语法了
        //  宏自己的名字或已定义的宏名：保留，展开结果里还要再识别一次（递归宏）
        //  其余标识符：改名为 name#N，并登记"内部名->原名"，让它仍能解析到全局绑定
        //renames保证同一次展开里同一个名字只改一次，所以模板里前后引用能对上
        Datum instantiate(const Datum& templ,const Bindings& bindings,const std::set<std::string>& variables,const std::vector<int>& indices,std::map<std::string,std::string>& renames,std::vector<std::pair<std::string,std::string>>& aliases,const std::string& self,const std::unordered_map<std::string,Macro>& defined_macros,long long& counter,int depth){
            if(depth>400){
                bad("macro expansion is too deep");
            }

            if(templ.getType()==Datum_Type::D_Symbol){
                const std::string name=symbol_text(templ);
                //模式变量：顺着indices一层层取到真正的语法片段
                if(variables.count(name)){
                    const auto found=bindings.find(name);
                    if(found==bindings.end()){
                        bad("pattern variable "+name+" is not bound");
                    }
                    const Binding* current=&found->second;
                    for(const int index:indices){
                        if(!current->sequence_||index>=(int)current->items_.size()){
                            bad("pattern variable "+name+" is used at the wrong ellipsis depth");
                        }
                        current=&current->items_[(size_t)index];
                    }
                    if(current->sequence_){
                        bad("pattern variable "+name+" needs more ellipses in the template");
                    }
                    return (current->value_);
                }
                if(is_keyword(name)){
                    return (templ);
                }
                //宏自己或者别的宏的名字必须保留：展开出来的结果里还要再识别一次
                if(name==self||defined_macros.count(name)){
                    return (templ);
                }
                //其余标识符改成唯一名，并登记"内部名->原名"的映射
                //这样它引用的全局过程仍然能解析到，而局部同名变量不会互相干扰
                const auto renamed=renames.find(name);
                if(renamed!=renames.end()){
                    return (make_symbol(renamed->second));
                }
                const std::string fresh=name+"#"+std::to_string(++counter);
                renames[name]=fresh;
                aliases.emplace_back(fresh,name);
                return (make_symbol(fresh));
            }

            if(templ.getType()==Datum_Type::D_Pair){
                const Sequence sequence=split_sequence(templ);
                std::vector<Datum> result;
                for(size_t i=0;i<sequence.elements_.size();){
                    //元素后面跟省略号就重复展开，重复次数由绑定长度决定
                    if(i+1<sequence.elements_.size()&&is_ellipsis(sequence.elements_[i+1])){
                        const int count=repetition_count(sequence.elements_[i],bindings,variables,indices);
                        for(int repeat=0;repeat<count;++repeat){
                            std::vector<int> next=indices;
                            next.push_back(repeat);
                            result.push_back(instantiate(sequence.elements_[i],bindings,variables,next,renames,aliases,self,defined_macros,counter,depth+1));
                        }
                        i+=2;
                    }
                    else{
                        result.push_back(instantiate(sequence.elements_[i],bindings,variables,indices,renames,aliases,self,defined_macros,counter,depth+1));
                        ++i;
                    }
                }
                Datum tail=sequence.dotted_?instantiate(sequence.tail_,bindings,variables,indices,renames,aliases,self,defined_macros,counter,depth+1):make_nil();
                return (rebuild(result,tail));
            }

            return (templ);
        }

        //展开上下文
        //一次顶层展开要用到的三样东西
        //单独拎出来是为了让下面的函数不用互相认识对方的类
        struct Context{
            std::unordered_map<std::string,Macro>& macros_;
            std::vector<std::pair<std::string,std::string>>& aliases_;
            long long& counter_;
        };

        Datum expand_form(Context& context,const Datum& datum,int depth);

        //生成一个不会和用户变量重名的临时符号
        Datum fresh_name(Context& context,const std::string& hint){
            return (make_symbol(hint+"#"+std::to_string(++context.counter_)));
        }

        //用第一条能匹配上的规则展开宏调用
        //匹配失败就换下一条；全都失败说明这个调用形状不对
        Datum expand_macro(Context& context,const Macro& macro,const Datum& form){
            std::set<std::string> literals(macro.literals_.begin(),macro.literals_.end());
            literals.insert(macro.name_);
            for(const auto& rule:macro.rules_){
                Bindings bindings;
                const std::set<std::string> variables=collect_variables(rule.pattern_,literals);
                if(!matches(rule.pattern_,form,bindings,variables,literals)){
                    continue;
                }
                std::map<std::string,std::string> renames;
                return (instantiate(rule.templ_,bindings,variables,{},renames,context.aliases_,macro.name_,context.macros_,context.counter_,0));
            }
            bad("no syntax rule matches "+macro.name_);
        }

        //(let ((x e) ...) body ...) 展开成 ((lambda (x ...) body ...) e ...)
        //初始化式在外层环境里求值，所以它们看不到这一组新绑定，这是普通let的语义
        Datum expand_let(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            if(form.elements_.size()<3){
                bad("let needs bindings and a body");
            }
            const Sequence bindings=split_sequence(form.elements_[1]);
            if(bindings.dotted_){
                bad("let: malformed binding list");
            }

            std::vector<Datum> names;
            std::vector<Datum> initializers;
            for(const auto& binding:bindings.elements_){
                const Sequence entry=split_sequence(binding);
                if(entry.dotted_||entry.elements_.size()!=2){
                    bad("let: each binding must be (name value)");
                }
                if(entry.elements_[0].getType()!=Datum_Type::D_Symbol){
                    bad("let: a binding name must be a symbol");
                }
                names.push_back(entry.elements_[0]);
                initializers.push_back(entry.elements_[1]);
            }

            std::vector<Datum> lambda;
            lambda.push_back(make_symbol("lambda"));
            lambda.push_back(make_list(names));
            for(size_t i=2;i<form.elements_.size();++i){
                lambda.push_back(form.elements_[i]);
            }

            std::vector<Datum> call;
            call.push_back(make_list(lambda));
            for(const auto& initializer:initializers){
                call.push_back(initializer);
            }
            (void)context;
            return (make_list(call));
        }

        //(letrec ((x e) ...) body ...) 展开成
        //(let ((x #f) ...) (set! x e) ... body ...)
        //先建占位绑定，再逐个赋值，这样初始化式里的lambda可以互相引用
        //（(letrec ((even? ...) (odd? ...)) ...) 里的odd?在分析even?时已经绑好了）。
        //占位初值是#f，这是项目对R5RS的简化：规范里此时读未初始化变量应当报错，
        //这里会安静地拿到#f，所以初始化式里只应该建lambda，不要立刻读别的名字。
        //赋值顺序按输入顺序，body在最后按begin的语义依次求值
        Datum expand_letrec(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            if(form.elements_.size()<3){
                bad("letrec needs bindings and a body");
            }
            const Sequence bindings=split_sequence(form.elements_[1]);
            if(bindings.dotted_){
                bad("letrec: malformed binding list");
            }

            std::vector<Datum> names;
            std::vector<Datum> initializers;
            for(const auto& binding:bindings.elements_){
                const Sequence entry=split_sequence(binding);
                if(entry.dotted_||entry.elements_.size()!=2){
                    bad("letrec: each binding must be (name value)");
                }
                if(entry.elements_[0].getType()!=Datum_Type::D_Symbol){
                    bad("letrec: a binding name must be a symbol");
                }
                names.push_back(entry.elements_[0]);
                initializers.push_back(entry.elements_[1]);
            }

            std::vector<Datum> placeholders;
            for(const auto& name:names){
                placeholders.push_back(make_list({name,make_boolean(false)}));
            }

            std::vector<Datum> body;
            for(size_t i=0;i<names.size();++i){
                body.push_back(make_list({make_symbol("set!"),names[i],initializers[i]}));
            }
            for(size_t i=2;i<form.elements_.size();++i){
                body.push_back(form.elements_[i]);
            }

            std::vector<Datum> let;
            let.push_back(make_symbol("let"));
            let.push_back(make_list(placeholders));
            for(const auto& expression:body){
                let.push_back(expression);
            }
            (void)context;
            return (make_list(let));
        }

        Datum make_cond_clause(Context& context,const std::vector<Datum>& clauses);

        //(cond clause ...) 逐条展开
        Datum expand_cond(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            std::vector<Datum> clauses(form.elements_.begin()+1,form.elements_.end());
            return (make_cond_clause(context,clauses));
        }

        //cond的分支展开
        //四种情况：没有分支、else分支、test-only分支、=>分支，其余是普通分支。
        //test-only和=>都要保证测试式只求值一次，所以用临时绑定把它接住；
        //else必须是最后一条，而且至少有一个结果式，否则就是写法错误；
        //所有分支都不匹配、又没有else时，展开成 (if #f #f)，求值得到Void
        Datum make_cond_clause(Context& context,const std::vector<Datum>& clauses){
            if(clauses.empty()){
                return (make_list({make_symbol("if"),make_boolean(false),make_boolean(false)}));
            }

            const Sequence clause=split_sequence(clauses[0]);
            if(clause.dotted_||clause.elements_.empty()){
                bad("cond: malformed clause");
            }
            const Datum test=clause.elements_[0];

            std::vector<Datum> remaining;
            remaining.push_back(make_symbol("cond"));
            for(size_t i=1;i<clauses.size();++i){
                remaining.push_back(clauses[i]);
            }
            const Datum rest=make_list(remaining);

            //(cond (else e ...)) 直接变成 (begin e ...)，而且必须是最后一条
            if(is_named(test,"else")){
                if(clauses.size()!=1){
                    bad("cond: else must be the last clause");
                }
                if(clause.elements_.size()<2){
                    bad("cond: else needs at least one expression");
                }
                std::vector<Datum> body;
                body.push_back(make_symbol("begin"));
                for(size_t i=1;i<clause.elements_.size();++i){
                    body.push_back(clause.elements_[i]);
                }
                return (make_list(body));
            }

            //(cond (test)) 没有结果式，测试为真时返回测试值本身
            if(clause.elements_.size()==1){
                const Datum temporary=fresh_name(context,"tmp");
                return (make_list({make_symbol("let"),
                                   make_list({make_list({temporary,test})}),
                                   make_list({make_symbol("if"),temporary,temporary,rest})}));
            }

            //(cond (test => proc)) 把测试值交给proc，proc只在测试为真时才求值
            if(clause.elements_.size()==3&&is_named(clause.elements_[1],"=>")){
                const Datum temporary=fresh_name(context,"tmp");
                const Datum receiver=clause.elements_[2];
                return (make_list({make_symbol("let"),
                                   make_list({make_list({temporary,test})}),
                                   make_list({make_symbol("if"),temporary,make_list({receiver,temporary}),rest})}));
            }

            //普通分支：(if test (begin e ...) (cond 剩下的))
            std::vector<Datum> body;
            body.push_back(make_symbol("begin"));
            for(size_t i=1;i<clause.elements_.size();++i){
                body.push_back(clause.elements_[i]);
            }
            return (make_list({make_symbol("if"),test,make_list(body),rest}));
        }

        //(and) 是#t，(and e) 就是e，多个参数展开成嵌套的if
        //短路和"返回原值"两个语义都靠if本身保证
        Datum expand_and(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            (void)context;
            if(form.elements_.size()==1){
                return (make_boolean(true));
            }
            if(form.elements_.size()==2){
                return (form.elements_[1]);
            }
            std::vector<Datum> rest;
            rest.push_back(make_symbol("and"));
            for(size_t i=2;i<form.elements_.size();++i){
                rest.push_back(form.elements_[i]);
            }
            return (make_list({make_symbol("if"),form.elements_[1],make_list(rest),make_boolean(false)}));
        }

        //(or) 是#f，(or e) 就是e，多个参数要先求值一次再判断，
        //所以用临时绑定接住，保证第一个参数不会被求值两次
        Datum expand_or(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            if(form.elements_.size()==1){
                return (make_boolean(false));
            }
            if(form.elements_.size()==2){
                return (form.elements_[1]);
            }
            std::vector<Datum> rest;
            rest.push_back(make_symbol("or"));
            for(size_t i=2;i<form.elements_.size();++i){
                rest.push_back(form.elements_[i]);
            }
            const Datum temporary=fresh_name(context,"tmp");
            return (make_list({make_symbol("let"),
                               make_list({make_list({temporary,form.elements_[1]})}),
                               make_list({make_symbol("if"),temporary,temporary,make_list(rest)})}));
        }

        //把一个datum展开到只剩核心语法
        //头部是宏就先实例化再继续展开；是派生形式就先改写成核心形式再继续；
        //都不是就原样递归处理每个子元素。
        //"继续展开"是递归调用自己：改写出来的结果里可能还有let/cond/宏，
        //必须一路改到头部不再是派生形式为止，所以每次改写完都从头再来。
        //两个例外：quote 原样返回（里面的东西是数据，不是代码）；
        //lambda/define的前两项（参数表、定义目标）不展开，否则 (define (f x) ...)
        //会被当成调用 f。
        //depth是防御措施：宏如果互相递归展开，这里会报错而不是爆栈
        Datum expand_form(Context& context,const Datum& datum,int depth){
            if(depth>500){
                bad("expression expands too deeply");
            }

            if(datum.getType()!=Datum_Type::D_Pair){
                return (datum);
            }

            const Datum head=car_of(datum);
            if(head.getType()==Datum_Type::D_Symbol){
                const std::string name=symbol_text(head);

                const auto macro=context.macros_.find(name);
                if(macro!=context.macros_.end()){
                    return (expand_form(context,expand_macro(context,macro->second,datum),depth+1));
                }

                if(name=="quote"){
                    return (datum);
                }
                if(name=="let"){
                    return (expand_form(context,expand_let(context,datum),depth+1));
                }
                if(name=="letrec"){
                    return (expand_form(context,expand_letrec(context,datum),depth+1));
                }
                if(name=="cond"){
                    return (expand_form(context,expand_cond(context,datum),depth+1));
                }
                if(name=="and"){
                    return (expand_form(context,expand_and(context,datum),depth+1));
                }
                if(name=="or"){
                    return (expand_form(context,expand_or(context,datum),depth+1));
                }
                if(name=="define-syntax"){
                    bad("define-syntax is only allowed at the top level");
                }

                const Sequence form=split_sequence(datum);

                //lambda的参数表和define的定义目标不能当表达式展开：
                //(define (f x) ...) 里的 (f x) 不是一次调用
                if(name=="lambda"||name=="define"){
                    std::vector<Datum> result;
                    const size_t first_body=2;
                    for(size_t i=0;i<form.elements_.size()&&i<first_body;++i){
                        result.push_back(form.elements_[i]);
                    }
                    for(size_t i=first_body;i<form.elements_.size();++i){
                        result.push_back(expand_form(context,form.elements_[i],depth+1));
                    }
                    return (rebuild(result,form.dotted_?form.tail_:make_nil()));
                }
            }

            const Sequence form=split_sequence(datum);
            std::vector<Datum> result;
            result.reserve(form.elements_.size());
            for(const auto& element:form.elements_){
                result.push_back(expand_form(context,element,depth+1));
            }
            const Datum tail=form.dotted_?expand_form(context,form.tail_,depth+1):make_nil();
            return (rebuild(result,tail));
        }

        //解析(define-syntax name (syntax-rules (literal ...) (pattern template) ...))
        //这里只做形状检查，真正匹配留给展开的时候
        Macro parse_macro(const Datum& datum){
            const Sequence form=split_sequence(datum);
            if(form.dotted_||form.elements_.size()!=3){
                bad("define-syntax needs a name and a syntax-rules form");
            }
            if(form.elements_[1].getType()!=Datum_Type::D_Symbol){
                bad("define-syntax: the macro name must be a symbol");
            }

            Macro macro;
            macro.name_=symbol_text(form.elements_[1]);

            const Sequence specification=split_sequence(form.elements_[2]);
            if(specification.dotted_||specification.elements_.size()<3||!is_named(specification.elements_[0],"syntax-rules")){
                bad("define-syntax: expected (syntax-rules (literals) (pattern template) ...)");
            }

            const Sequence literals=split_sequence(specification.elements_[1]);
            if(literals.dotted_){
                bad("syntax-rules: malformed literal list");
            }
            for(const auto& literal:literals.elements_){
                if(literal.getType()!=Datum_Type::D_Symbol){
                    bad("syntax-rules: literals must be identifiers");
                }
                macro.literals_.push_back(symbol_text(literal));
            }

            for(size_t i=2;i<specification.elements_.size();++i){
                const Sequence rule=split_sequence(specification.elements_[i]);
                if(rule.dotted_||rule.elements_.size()!=2){
                    bad("syntax-rules: each rule must be (pattern template)");
                }
                if(rule.elements_[0].getType()!=Datum_Type::D_Pair){
                    bad("syntax-rules: a pattern must be a list");
                }
                if(!is_named(car_of(rule.elements_[0]),macro.name_)){
                    bad("syntax-rules: a pattern must start with the macro name");
                }
                macro.rules_.push_back(Rule{rule.elements_[0],rule.elements_[1]});
            }
            return (macro);
        }
    }

    //展开器的持久状态：宏表、别名表、计数器和"定义区是否还没结束"的标志
    //它们要跨多次顶层展开一直保留，所以藏在Impl里
    struct Expander::Impl{
        std::unordered_map<std::string,Macro> macros_;
        std::vector<std::pair<std::string,std::string>> aliases_;
        bool definition_section_open_=true;
        long long counter_=0;
    };

    Expander::Expander():impl_(std::make_unique<Impl>()){}
    Expander::~Expander()=default;
    Expander::Expander(Expander&&) noexcept=default;
    Expander& Expander::operator=(Expander&&) noexcept=default;

    //展开一个顶层datum
    //define-syntax本身不产生表达式，登记完宏就返回nullopt；
    //它只能出现在第一个普通表达式之前，之后出现就报错
    std::optional<Datum_Utility::Datum> Expander::expand_top_level(const Datum_Utility::Datum& datum){
        if(datum.getType()==Datum_Type::D_Pair&&is_named(car_of(datum),"define-syntax")){
            if(!impl_->definition_section_open_){
                bad("macro definitions must appear before the first expression");
            }
            Macro macro=parse_macro(datum);
            impl_->macros_[macro.name_]=std::move(macro);
            return (std::nullopt);
        }

        impl_->definition_section_open_=false;
        Context context{impl_->macros_,impl_->aliases_,impl_->counter_};
        return (expand_form(context,datum,0));
    }

    //把展开过程中攒下的别名登记进编译期环境
    //Analyzer遇到那些内部名字时，就能顺着别名找到定义处的全局绑定
    void Expander::register_aliases(Frame::CompileEnv& environment) const{
        for(const auto& alias:impl_->aliases_){
            environment.add_alias(alias.first,alias.second);
        }
    }
}
