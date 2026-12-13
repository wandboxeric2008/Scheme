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
        //判断datum是否：类型为symbol且内容为name
        bool is_named(const Datum& datum,const std::string& name){
            return datum.getType()==Datum_Type::D_Symbol&&symbol_text(datum)==name;
        }
        //判断datum是否：类型为symbol且内容为"..."
        bool is_ellipsis(const Datum& datum){
            return is_named(datum,"...");
        }
        //一组变量的封装
        struct Binding{
            Datum value_=make_nil();//普通变量存在这里
            std::vector<Binding> items_;//...对应的变量存这里
            bool sequence_=false;//本封装里是否是一串变量
        };
        using Bindings=std::map<std::string,Binding>;
        //一条宏改写规则的封装
        struct Rule{
            Datum pattern_;//输入格式（宏方式输入）
            Datum templ_;//处理格式（宏改写结果）
        };
        //一个宏的封装
        struct Macro{
            std::string name_;//名字
            std::vector<std::string> literals_;//特殊标记（需要被当成symbol而非variable的东西）
            std::vector<Rule> rules_;//改写规则
        };
        //一个列表的封装
        struct Sequence{
            std::vector<Datum> elements_;//列表展开成vector
            Datum tail_=make_nil();//尾巴
            bool dotted_=false;//true代表不是proper-list，false代表是proper-list
        };
        //将datum变成一个列表的封装并返回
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
            return sequence;
        }
        //按向量elements和尾巴tail重新拼成列表并返回
        Datum rebuild(const std::vector<Datum>& elements,const Datum& tail){
            return make_list_with_tail(elements,tail);
        }
        //收集一段模式里出现的有效模式变量名，写入out里
        //pattern为当前检查的模式
        //variables为所有属于该模式的变量名的集合
        //out为本次收集到的模式变量名的集合
        //考虑了0次重复，也收入out
        void collect_names(const Datum& pattern,const std::set<std::string>& variables,std::set<std::string>& out){
            //遍历pattern中每个类型为symbol的东西，只要属于variables，就记入out
            if(pattern.getType()==Datum_Type::D_Symbol){
                const std::string name=symbol_text(pattern);
                if(variables.count(name)){
                    out.insert(name);
                }
                return;
            }
            if(pattern.getType()==Datum_Type::D_Pair){
                //pair就拆成向量，再用for将向量中元素一个一个喂给collect_names识别
                const Sequence sequence=split_sequence(pattern);
                for(const auto& element:sequence.elements_){
                    collect_names(element,variables,out);
                }
                if(sequence.dotted_){
                    collect_names(sequence.tail_,variables,out);
                }
            }
        }
        bool matches(const Datum& pattern,const Datum& form,Bindings& bindings,const std::set<std::string>& variables,const std::set<std::string>& literals);
        //判断pattern和form是否匹配
        //pattern是模式
        //form是输入
        //index、position分别代表模式、输入的角标
        //bindings代表已匹配的模式变量与其值的绑定关系的封装
        //variables是模式变量的名字集合
        //literals字面量标识符的集合
        //注意：Bindings=map<string,Binding>，bindings的类型是Bindings，是变量名和值的绑定关系！
        bool matches_sequence(const Sequence& pattern,const Sequence& form,size_t index,size_t position,Bindings& bindings,const std::set<std::string>& variables,const std::set<std::string>& literals){
        //遇到"..."，先贪心，再回溯
        
            //如果pattern走完了，它的tail必须能吃掉剩余的form
            if(index==pattern.elements_.size()){
                //把剩余form放到一个datum-pair里
                Datum rest=form.tail_;
                for(size_t i=form.elements_.size();i>position;i--){
                    rest=make_pair(form.elements_[i-1],rest);
                }
                //如果pattern不是proper-list，那就尝试匹配patterntail与刚造的那个pair
                if(pattern.dotted_){
                    return matches(pattern.tail_,rest,bindings,variables,literals);
                }
                //如果pattern是proper-list，那就只有rest是nil的时候才能匹配
                return is_nil(rest);
            }
            const bool repeated=(index+1<pattern.elements_.size()&&is_ellipsis(pattern.elements_[index+1]));//判断下一个pattern元素是否为"..."
            //如果下一个pattern元素是普通元素，那么当前位置的pattern元素直接和当前位置的输入匹配，然后两边各进一格
            if(!repeated){
                //这一位的pattern和form得匹配，同时form必须存在下一个元素，否则false
                if(position>=form.elements_.size()||!matches(pattern.elements_[index],form.elements_[position],bindings,variables,literals)){
                    return false;
                }
                return matches_sequence(pattern,form,index+1,position+1,bindings,variables,literals);
            }
            //若下一个pattern元素为"..."，先贪心再回溯
            const size_t maximum=form.elements_.size()-position;
            //注意：scheme中"..."的意思是前面的元素可以重复若干次（包括0次）
            //因此count要从maximum+1到0要遍历一遍
            for(size_t count=maximum+1;count>0;count--){
                //代表已经匹配的模式变量的封装
                Bindings base=bindings;//每次都要从bindings这个名单开始，这样弄完不会留痕影响下一轮绑定
                std::vector<Bindings> iterations;//记录绑定表
                iterations.reserve(count);//提前留好空间，避免后续不断扩容
                bool okay=true;
                for(size_t i=0;i<count;++i){
                    Bindings one=base;
                    //后面的form首先得和pattern[index]匹配，才能被"..."吃掉
                    if(!matches(pattern.elements_[index],form.elements_[position+i],one,variables,literals)){
                        //有一个不匹配，就无法连续了
                        okay=false;
                        break;
                    }
                    //如果能连续匹配，就存入iterations
                    iterations.push_back(std::move(one));
                }
                if(!okay){
                    //无法连续肯定不行，直接下一轮
                    continue;
                }
                //走到这里，说明能够连续吃掉count个元素，并且绑定关系存入了iterations
                //找出这次重复新绑定的变量，它们要合成一个序列
                std::set<std::string> fresh;//相对于bindings，iterations中新增绑定的变量名
                for(const auto& iteration:iterations){
                    for(const auto& entry:iteration){
                        //iteration中出现而base中没有，将变量名加入fresh
                        if(!base.count(entry.first)){
                            fresh.insert(entry.first);
                        }
                    }
                }
                //零次重复也要建一个空序列
                std::set<std::string> repeated_variables;
                collect_names(pattern.elements_[index],variables,repeated_variables);
                for(const auto& name:repeated_variables){
                    //已经绑定或刚刚绑定都行，下一个
                    if(base.count(name)||fresh.count(name)){
                        continue;
                    }

                    //没绑定过，存入base里
                    
                    Binding empty;
                    empty.sequence_=true;//注意：存入的变量一定是一串，只是可能长度为0
                    base[name]=std::move(empty);
                }
                //把每次迭代里同一个变量的绑定按顺序串起来
                for(const auto& name:fresh){
                    Binding repeated_binding;
                    repeated_binding.sequence_=true;//穿起来的一定是sequence，只是长度可能为1
                    for(const auto& iteration:iterations){
                        const auto found=iteration.find(name);
                        //没有就跳过
                        if(found==iteration.end()){
                            continue;
                        }
                        //有就追加一个绑定值
                        repeated_binding.items_.push_back(found->second);
                    }
                    base[name]=std::move(repeated_binding);
                    //全部合并到base
                }
                //更新base，递归
                if(matches_sequence(pattern,form,index+2,position+count,base,variables,literals)){
                    //若匹配成功，更新bindings，返回true
                    bindings=std::move(base);
                    return true;
                }
                //若匹配失败，继续尝试下一个count
            }
            //全部匹配失败，说明无法匹配
            return false;
        }
        //判断pattern和form是否匹配
        //pattern是模式
        //form是输入
        //bindings是已匹配的变量与值的绑定表
        //variables是所有模式变量的名称的集合
        //literals是所有模式字面量的集合
        bool matches(const Datum& pattern,const Datum& form,Bindings& bindings,const std::set<std::string>& variables,const std::set<std::string>& literals){
        //- 模式变量一旦出现就绑定，再次绑定必须和已绑定的结构相同
        //- 字面量（含宏名本身）只按名字匹配
            //如果是symbol
            if(pattern.getType()==Datum_Type::D_Symbol){
                const std::string name=symbol_text(pattern);
                //"_"匹配任何东西
                if(name=="_"){
                    return true;
                }
                //如果是模式字面量，或者不是模式变量，必须和name一模一样
                if(literals.count(name)||!variables.count(name)){
                    return is_named(form,name);
                }
                //就是普通symbol
                const auto found=bindings.find(name);
                //曾经绑定过
                if(found!=bindings.end()){
                    //sequence_表明了不能多次绑定，返回false
                    if(found->second.sequence_){
                        return false;
                    }
                    //可以多次绑定，但绑定的值必须一样，判断即可
                    return datum_equal(found->second.value_,form);
                }
                //没绑定过，现在绑定，返回true
                Binding binding;
                binding.value_=form;
                bindings[name]=std::move(binding);
                return true;
            }
            //如果是列表（允许空-nil）
            if(pattern.getType()==Datum_Type::D_Pair||pattern.getType()==Datum_Type::D_NIL){
                //类型不一样，false
                if(form.getType()!=Datum_Type::D_Pair&&form.getType()!=Datum_Type::D_NIL){
                    return false;
                }
                //类型一样，拆成vector一个个匹配，返回结果
                const Sequence pattern_sequence=split_sequence(pattern);
                const Sequence form_sequence=split_sequence(form);
                return matches_sequence(pattern_sequence,form_sequence,0,0,bindings,variables,literals);
            }
            //其它类型，直接比较是否相同
            return datum_equal(pattern,form);
        }
        //扫一遍模式，把所有模式变量名返回
        //不包括："_"、"..."、模式字面量
        //pattern是模式
        //literals是模式字面量的集合
        std::set<std::string> collect_variables(const Datum& pattern,const std::set<std::string>& literals){
            std::set<std::string> variables;//模式变量名集合
            //弄一个工具函数，输入datum，如果是"_"、"..."、模式字面量，不管；否则就将模式变量名加入variables中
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
                    //pair依旧拆成向量处理
                    const Sequence sequence=split_sequence(datum);
                    for(const auto& element:sequence.elements_){
                        walk(element);
                    }
                    if(sequence.dotted_){
                        walk(sequence.tail_);
                    }
                }
            };
            walk(pattern);//调用工具函数解决
            return variables;
        }
        //判断name是否为字面量需要原样保留，不能替换成别的
        bool is_keyword(const std::string& name){
            static const std::set<std::string> keywords={"quote","if","begin","define","set!","lambda","let","letrec","cond","and","or","else","=>","define-syntax","syntax-rules","unquote","unquote-splicing","quasiquote","..."};
            return keywords.count(name)!=0;
        }
        //返回模板中"..."需要展开的次数
        //templ是需要检查的模板片段
        //bindings是已绑定的<变量名-值>表
        //variables是变量名集合
        //indices是当前所处重复层级的下标路径，用来沿着嵌套的序列绑定找到当前层的数据
        int repetition_count(const Datum& templ,const Bindings& bindings,const std::set<std::string>& variables,const std::vector<int>& indices){
        //如果...前的结构中有多个变量，那它们的重复次数需一样，这是这个函数自带的纠错功能
            std::vector<int> counts;//...前面的结构中每个变量的重复次数记录于此
            std::function<void(const Datum&)> walk=[&](const Datum& datum){
                //类型为symbol
                if(datum.getType()==Datum_Type::D_Symbol){
                    const std::string name=symbol_text(datum);
                    //不是模式变量，不管
                    if(!variables.count(name)){
                        return;
                    }
                    //是模式变量
                    const auto found=bindings.find(name);//如果找到，就是指向<name,binding>的迭代器
                    if(found==bindings.end()){
                        //没绑定过，不管
                        return;
                    }
                    //是模式变量且绑定过
                    const Binding* current=&found->second;//指向name对应binding的指针
                    for(const int index:indices){
                        //但它不是...的展开对象
                        if(!current->sequence_||index>=(int)current->items_.size()){
                            return;
                        }
                        //是...的展开对象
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
            return counts[0];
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
                    return current->value_;
                }
                if(is_keyword(name)){
                    return templ;
                }
                //宏自己或者别的宏的名字必须保留：展开出来的结果里还要再识别一次
                if(name==self||defined_macros.count(name)){
                    return templ;
                }
                //其余标识符改成唯一名，并登记"内部名->原名"的映射
                //这样它引用的全局过程仍然能解析到，而局部同名变量不会互相干扰
                const auto renamed=renames.find(name);
                if(renamed!=renames.end()){
                    return make_symbol(renamed->second);
                }
                const std::string fresh=name+"#"+std::to_string(++counter);
                renames[name]=fresh;
                aliases.emplace_back(fresh,name);
                return make_symbol(fresh);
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
                return rebuild(result,tail);
            }

            return templ;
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
            return make_symbol(hint+"#"+std::to_string(++context.counter_));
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
                return instantiate(rule.templ_,bindings,variables,{},renames,context.aliases_,macro.name_,context.macros_,context.counter_,0);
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
            return make_list(call);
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
            return make_list(let);
        }

        Datum make_cond_clause(Context& context,const std::vector<Datum>& clauses);

        //(cond clause ...) 逐条展开
        Datum expand_cond(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            std::vector<Datum> clauses(form.elements_.begin()+1,form.elements_.end());
            return make_cond_clause(context,clauses);
        }

        //cond的分支展开
        //四种情况：没有分支、else分支、test-only分支、=>分支，其余是普通分支。
        //test-only和=>都要保证测试式只求值一次，所以用临时绑定把它接住；
        //else必须是最后一条，而且至少有一个结果式，否则就是写法错误；
        //所有分支都不匹配、又没有else时，展开成 (if #f #f)，求值得到Void
        Datum make_cond_clause(Context& context,const std::vector<Datum>& clauses){
            if(clauses.empty()){
                return make_list({make_symbol("if"),make_boolean(false),make_boolean(false)});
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
                return make_list(body);
            }

            //(cond (test)) 没有结果式，测试为真时返回测试值本身
            if(clause.elements_.size()==1){
                const Datum temporary=fresh_name(context,"tmp");
                return make_list({make_symbol("let"),
                                   make_list({make_list({temporary,test})}),
                                   make_list({make_symbol("if"),temporary,temporary,rest})});
            }

            //(cond (test => proc)) 把测试值交给proc，proc只在测试为真时才求值
            if(clause.elements_.size()==3&&is_named(clause.elements_[1],"=>")){
                const Datum temporary=fresh_name(context,"tmp");
                const Datum receiver=clause.elements_[2];
                return make_list({make_symbol("let"),
                                   make_list({make_list({temporary,test})}),
                                   make_list({make_symbol("if"),temporary,make_list({receiver,temporary}),rest})});
            }

            //普通分支：(if test (begin e ...) (cond 剩下的))
            std::vector<Datum> body;
            body.push_back(make_symbol("begin"));
            for(size_t i=1;i<clause.elements_.size();++i){
                body.push_back(clause.elements_[i]);
            }
            return make_list({make_symbol("if"),test,make_list(body),rest});
        }

        //(and) 是#t，(and e) 就是e，多个参数展开成嵌套的if
        //短路和"返回原值"两个语义都靠if本身保证
        Datum expand_and(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            (void)context;
            if(form.elements_.size()==1){
                return make_boolean(true);
            }
            if(form.elements_.size()==2){
                return form.elements_[1];
            }
            std::vector<Datum> rest;
            rest.push_back(make_symbol("and"));
            for(size_t i=2;i<form.elements_.size();++i){
                rest.push_back(form.elements_[i]);
            }
            return make_list({make_symbol("if"),form.elements_[1],make_list(rest),make_boolean(false)});
        }

        //(or) 是#f，(or e) 就是e，多个参数要先求值一次再判断，
        //所以用临时绑定接住，保证第一个参数不会被求值两次
        Datum expand_or(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            if(form.elements_.size()==1){
                return make_boolean(false);
            }
            if(form.elements_.size()==2){
                return form.elements_[1];
            }
            std::vector<Datum> rest;
            rest.push_back(make_symbol("or"));
            for(size_t i=2;i<form.elements_.size();++i){
                rest.push_back(form.elements_[i]);
            }
            const Datum temporary=fresh_name(context,"tmp");
            return make_list({make_symbol("let"),
                               make_list({make_list({temporary,form.elements_[1]})}),
                               make_list({make_symbol("if"),temporary,temporary,make_list(rest)})});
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
                return datum;
            }

            const Datum head=car_of(datum);
            if(head.getType()==Datum_Type::D_Symbol){
                const std::string name=symbol_text(head);

                const auto macro=context.macros_.find(name);
                if(macro!=context.macros_.end()){
                    return expand_form(context,expand_macro(context,macro->second,datum),depth+1);
                }

                if(name=="quote"){
                    return datum;
                }
                if(name=="let"){
                    return expand_form(context,expand_let(context,datum),depth+1);
                }
                if(name=="letrec"){
                    return expand_form(context,expand_letrec(context,datum),depth+1);
                }
                if(name=="cond"){
                    return expand_form(context,expand_cond(context,datum),depth+1);
                }
                if(name=="and"){
                    return expand_form(context,expand_and(context,datum),depth+1);
                }
                if(name=="or"){
                    return expand_form(context,expand_or(context,datum),depth+1);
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
                    return rebuild(result,form.dotted_?form.tail_:make_nil());
                }
            }

            const Sequence form=split_sequence(datum);
            std::vector<Datum> result;
            result.reserve(form.elements_.size());
            for(const auto& element:form.elements_){
                result.push_back(expand_form(context,element,depth+1));
            }
            const Datum tail=form.dotted_?expand_form(context,form.tail_,depth+1):make_nil();
            return rebuild(result,tail);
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
            return macro;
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
            return std::nullopt;
        }

        impl_->definition_section_open_=false;
        Context context{impl_->macros_,impl_->aliases_,impl_->counter_};
        return expand_form(context,datum,0);
    }

    //把展开过程中攒下的别名登记进编译期环境
    //Analyzer遇到那些内部名字时，就能顺着别名找到定义处的全局绑定
    void Expander::register_aliases(Frame::CompileEnv& environment) const{
        for(const auto& alias:impl_->aliases_){
            environment.add_alias(alias.first,alias.second);
        }
    }
}
