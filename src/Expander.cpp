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
            std::vector<std::string> literals_;//特殊标记（需要被当成字面量而非variable的东西）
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
            //【dsh】count 是 size_t（无符号）：不能用 count>=0 当循环条件——匹配全部失败时 count 会回绕成极大值，
            //【dsh】下一轮 iterations.reserve(count) 抛异常，后面的宏规则就永远轮不到；
            //【dsh】条件必须写成 count-->0（从 maximum 递减到 0 含 0），保证能在 0 处正常退出
            for(size_t count=maximum;count>=0;count--){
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
                    if(count==0){
                        break;
                    }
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
                        if(count==0){
                            break;
                        }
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
                            if(count==0){
                                break;
                            }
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
                if(count==0){
                    break;
                }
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
        //templ是...前面需要检查的模板片段
        //bindings是已绑定的<变量名-值>表
        //variables是变量名集合
        //indices是当前所处重复层级的下标路径，用来沿着嵌套的序列绑定找到当前层的数据
        int repetition_count(const Datum& templ,const Bindings& bindings,const std::set<std::string>& variables,const std::vector<int>& indices){
        //如果...前的结构中有多个变量，那它们的重复次数需一样，这是这个函数自带的纠错功能
            std::vector<int> counts;//...前面的结构中每个变量的重复次数记录于此
            
            //函数：在count后面追加一个元素，记录datum按照indices路径走到的层的展开重复次数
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
                    //根据indices走到对应的层级
                    for(const int index:indices){
                        //无法走到，说明此路径不提供重复次数，结束即可
                        if(!current->sequence_||index>=(int)current->items_.size()){
                            return;
                        }
                        //能走到，继续沿着indices进入相应的层级
                        current=&current->items_[(size_t)index];
                    }
                    //走到了对应的层级，如果这一层有展开，就几下重复次数
                    if(current->sequence_){
                        counts.push_back((int)current->items_.size());
                    }
                    return;
                }
                //类型为pair，展开成vector后递归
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
            //直接调用刚刚的函数
            walk(templ);
            if(counts.empty()){
                //错误：...前面没有模式变量
                bad("template ellipsis has no pattern variable to repeat");
            }
            for(const int count:counts){
                if(count!=counts[0]){
                    //错误：不同变量重复次数不同
                    bad("template ellipsis repeats at inconsistent lengths");
                }
            }
            //返回重复次数
            return counts[0];
        }
        //按匹配关系，将所有模式变量名换成真实值
        //templ是当前正在处理的模板片段
        //bindings是<变量-值>的绑定表
        //variables是所有模式变量名称的集合
        //indices是当前所处重复层级的下标路径
        //renames记录已经改名的标识符，避免同一个名字重复改名，格式：renames[<原始名>]=<改写名>
        //aliases记录宏改写出的新名与原始名的对应关系，格式：vector<pair<改写名,原始名>>
        //self是当前正在展开的宏的名字
        //defined_macros是当前已经定义的宏表
        //counter是生成唯一内部名字时使用的计数器
        //depth是当前的递归深度，防止递归过深
        //【dsh】rename=false 表示当前处于 (quote data) 数据内部：普通标识符不改名，模式变量照常替换
        Datum instantiate(const Datum& templ,const Bindings& bindings,const std::set<std::string>& variables,const std::vector<int>& indices,std::map<std::string,std::string>& renames,std::vector<std::pair<std::string,std::string>>& aliases,const std::string& self,const std::unordered_map<std::string,Macro>& defined_macros,long long& counter,int depth,bool rename=true){
        //模板里不是模式变量的标识符会被变成唯一改写名
        //renames保证同一次展开里同一个名字只改一次，所以模板里前后引用能对上
            //防止递归深度过深
            if(depth>400){
                bad("macro expansion is too deep");
            }
            //类型为symbol
            if(templ.getType()==Datum_Type::D_Symbol){
                const std::string name=symbol_text(templ);
                //如果是模式变量
                if(variables.count(name)){
                    const auto found=bindings.find(name);
                    //没绑定过值，无法计算，报错退出
                    if(found==bindings.end()){
                        bad("pattern variable "+name+" is not bound");
                    }
                    const Binding* current=&found->second;
                    //顺着indices一层层取到真正的语法片段
                    for(const int index:indices){
                        //无法进入下一层或index超过下一层的角标的范围，报错退出
                        if(!current->sequence_||index>=(int)current->items_.size()){
                            bad("pattern variable "+name+" is used at the wrong ellipsis depth");
                        }
                        current=&current->items_[(size_t)index];
                    }
                    if(current->sequence_){
                        //indices层数不够，报错退出
                        //变量最终对应必须是一个值，不可能是sequence_
                        bad("pattern variable "+name+" needs more ellipses in the template");
                    }
                    //返回绑定的值
                    return current->value_;
                }
                //如果是关键模式字面量，需要原样保留，直接还原
                if(is_keyword(name)){
                    return templ;
                }
                //如果是宏的名字（包括自己的名字），必须保留，直接还原
                if(name==self||defined_macros.count(name)){
                    return templ;
                }
                //【dsh】quote 数据里的普通标识符原样保留：改名会改变数据本身（'hello 会变成 hello#1）
                if(!rename){
                    return templ;
                }

                //其余的symbol统一改写成唯一名，并维护好aliases和renames
                //这样这些symbol能正常解析，且避免了局部同名的干扰

                //symbol-name是否改写过，改写过则为迭代器，否则为renames.end()
                const auto renamed=renames.find(name);
                if(renamed!=renames.end()){
                    //改写过，直接返回改写名
                    return make_symbol(renamed->second);
                }
                //没改写过，构造唯一改写名，维护renames和aliases，返回改写名
                counter++;
                const std::string fresh=name+"#"+std::to_string(counter);
                renames[name]=fresh;
                aliases.emplace_back(fresh,name);
                return make_symbol(fresh);
            }
            //类型为pair
            if(templ.getType()==Datum_Type::D_Pair){
                const Sequence sequence=split_sequence(templ);
                //【dsh】(quote data) 特判：data 是数据不是代码，递归时把 rename 关掉；
                //【dsh】模式变量的替换发生在 symbol 分支更早的位置，不受 rename 影响
                if(sequence.elements_.size()==2&&is_named(sequence.elements_[0],"quote")){
                    return make_list({make_symbol("quote"),instantiate(sequence.elements_[1],bindings,variables,indices,renames,aliases,self,defined_macros,counter,depth+1,false)});
                }
                std::vector<Datum> result;//存储最终的结果
                for(size_t i=0;i<sequence.elements_.size();){
                    if(i+1<sequence.elements_.size()&&is_ellipsis(sequence.elements_[i+1])){
                        //元素后面跟省略号就重复展开，重复次数由repetition_count函数提供
                        const int count=repetition_count(sequence.elements_[i],bindings,variables,indices);
                        for(int repeat=0;repeat<count;repeat++){
                            //这样循环，把这一层的[0][1]...[count-1]都变成结果
                            std::vector<int> next=indices;//在原先路径基础上搭
                            next.push_back(repeat);//补充搭建incides
                            //递归调用
                            result.push_back(instantiate(sequence.elements_[i],bindings,variables,next,renames,aliases,self,defined_macros,counter,depth+1));
                        }
                        i+=2;//跳过省略号
                    }
                    else{
                        //元素后面不是省略号，直接递归调用即可
                        result.push_back(instantiate(sequence.elements_[i],bindings,variables,indices,renames,aliases,self,defined_macros,counter,depth+1));
                        i++;
                    }
                }
                //处理最后一个元素
                Datum tail=sequence.dotted_?instantiate(sequence.tail_,bindings,variables,indices,renames,aliases,self,defined_macros,counter,depth+1):make_nil();
                //返回结果
                return rebuild(result,tail);
            }
            //其余类型不需要处理，直接返回
            return templ;
        }
        //一次宏展开的原料的封装
        struct Context{
            std::unordered_map<std::string,Macro>& macros_;//当前已定义的宏<宏名称,宏的封装>
            std::vector<std::pair<std::string,std::string>>& aliases_;//别名记录vector<pair<别名,原始名>>
            long long& counter_;//生成别名使用的计数器
        };
        Datum expand_form(Context& context,const Datum& datum,int depth);
        //生成并返回一个改写名
        Datum fresh_name(Context& context,const std::string& hint){
            context.counter_++;
            return make_symbol(hint+"#"+std::to_string(context.counter_));
        }
        //返回宏改写的结果
        Datum expand_macro(Context& context,const Macro& macro,const Datum& form){
            std::set<std::string> literals(macro.literals_.begin(),macro.literals_.end());//字面量集合
            literals.insert(macro.name_);
            //按顺序尝试，用第一条能匹配上的规则改写宏
            for(const auto& rule:macro.rules_){
                Bindings bindings;
                const std::set<std::string> variables=collect_variables(rule.pattern_,literals);//所有模式变量名的集合
                //这一条无法匹配，跳过
                if(!matches(rule.pattern_,form,bindings,variables,literals)){
                    continue;
                }

                //能匹配，返回改写结果

                std::map<std::string,std::string> renames;
                return instantiate(rule.templ_,bindings,variables,{},renames,context.aliases_,macro.name_,context.macros_,context.counter_,0);
            }
            //都不匹配，说明输入格式错误，报错
            bad("no syntax rule matches "+macro.name_);
        }
        //(let ((x value) ...) body ...) → ((lambda (x ...) body ...) value ...)
        //改写let并返回结果
        Datum expand_let(Context& context,const Datum& datum){
            
            //(let binding body)：pair → vector

            const Sequence form=split_sequence(datum);//输入（vector形式）
            //【dsh】外层必须是 proper list：(let ((x 1)) x . foo) 这类点对会把尾部静默丢掉，必须先拒绝
            if(form.dotted_){
                bad("let: expected a proper list");
            }
            //检查参数个数
            if(form.elements_.size()<3){
                bad("let needs bindings and a body");
            }
            //binding：pair → vector
            const Sequence bindings=split_sequence(form.elements_[1]);
            //语法规定binding必须为proper-list，非法则报错
            if(bindings.dotted_){
                bad("let: malformed binding list");
            }
            std::vector<Datum> names;//记录作用域内创建的变量名
            std::vector<Datum> initializers;//记录作用域内变量的初始化值
            //处理binding
            for(const auto& binding:bindings.elements_){
                const Sequence entry=split_sequence(binding);
                //检查格式：properlist、(variable value)、类型
                if(entry.dotted_||entry.elements_.size()!=2){
                    bad("let: each binding must be (name value)");
                }
                if(entry.elements_[0].getType()!=Datum_Type::D_Symbol){
                    bad("let: a binding name must be a symbol");
                }
                //格式正确，记录
                names.push_back(entry.elements_[0]);
                initializers.push_back(entry.elements_[1]);
            }
            //改写：(lambda (x ...) body ...)
            std::vector<Datum> lambda;
            lambda.push_back(make_symbol("lambda"));
            lambda.push_back(make_list(names));
            for(size_t i=2;i<form.elements_.size();i++){
                lambda.push_back(form.elements_[i]);
            }
            //改写：((lambda (x ...) body ...) value ...)
            std::vector<Datum> call;
            call.push_back(make_list(lambda));
            for(const auto& initializer:initializers){
                call.push_back(initializer);
            }
            return make_list(call);
        }
        //(letrec ((x e) ...) body ...) → (let ((x #f) ...) (set! x value) ... body ...)
        //改写并返回
        Datum expand_letrec(Context& context,const Datum& datum){
        //先根据变量名占位，再依次赋值，这样后面的可以使用前面的初始化
        //占位初值是#f，因此即使未初始化的变量也不会报错
            const Sequence form=split_sequence(datum);//输入(vector形式)
            //检查参数个数
            //【dsh】外层必须是 proper list：(letrec () 42 . foo) 这类点对会把尾部静默丢掉，必须先拒绝
            if(form.dotted_){
                bad("letrec: expected a proper list");
            }
            if(form.elements_.size()<3){
                bad("letrec needs bindings and a body");
            }
            const Sequence bindings=split_sequence(form.elements_[1]);
            if(bindings.dotted_){
                //规定不允许非properlist
                bad("letrec: malformed binding list");
            }
            std::vector<Datum> names;//变量名
            std::vector<Datum> initializers;//变量值
            for(const auto& binding:bindings.elements_){
                const Sequence entry=split_sequence(binding);
                //检查格式：properlist、(variable value)、类型
                if(entry.dotted_||entry.elements_.size()!=2){
                    bad("letrec: each binding must be (name value)");
                }
                if(entry.elements_[0].getType()!=Datum_Type::D_Symbol){
                    bad("letrec: a binding name must be a symbol");
                }
                names.push_back(entry.elements_[0]);
                initializers.push_back(entry.elements_[1]);
            }
            //写出：(variable #f) ...
            std::vector<Datum> placeholders;//所有<变量名,false>的集合
            for(const auto& name:names){
                placeholders.push_back(make_list({name,make_boolean(false)}));
            }
            //写出：(set! variable value) ...
            std::vector<Datum> body;
            for(size_t i=0;i<names.size();++i){
                body.push_back(make_list({make_symbol("set!"),names[i],initializers[i]}));
            }
            //写出：(set! variable value) ... body ...
            for(size_t i=2;i<form.elements_.size();++i){
                body.push_back(form.elements_[i]);
            }
            //写出：(let ((variable #f) ...) (set! variable value) ... body ...)
            //并反回
            std::vector<Datum> let;
            let.push_back(make_symbol("let"));
            let.push_back(make_list(placeholders));
            for(const auto& expression:body){
                let.push_back(expression);
            }
            return make_list(let);
        }
        Datum make_cond_clause(Context& context,const std::vector<Datum>& clauses);
        //(cond clause ...)全部展开并返回
        Datum expand_cond(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            //【dsh】外层必须是 proper list：(cond . foo) 会被静默当成空 cond，必须先拒绝
            if(form.dotted_){
                bad("cond: expected a proper list");
            }
            std::vector<Datum> clauses(form.elements_.begin()+1,form.elements_.end());
            return make_cond_clause(context,clauses);
        }
        //cond的分支展开
        Datum make_cond_clause(Context& context,const std::vector<Datum>& clauses){
        //四种情况
        //没有分支
        //else分支（else必须是最后一条，而且至少有一个结果式，否则报错）
        //test-only分支
        //=>分支
        //其余是普通分支
        //test-only和=>都要保证测试式只求值一次，所以用临时绑定把它接住；
        //
        //所有分支都不匹配且没有else时，展开成(if #f #f)，求值得void
            if(clauses.empty()){
                return make_list({make_symbol("if"),make_boolean(false),make_boolean(false)});
            }
            const Sequence clause=split_sequence(clauses[0]);//第一句clause
            if(clause.dotted_||clause.elements_.empty()){
                bad("cond: malformed clause");
            }
            const Datum test=clause.elements_[0];
            std::vector<Datum> remaining;//从第二条claus开始记录
            remaining.push_back(make_symbol("cond"));
            for(size_t i=1;i<clauses.size();++i){
                remaining.push_back(clauses[i]);
            }
            const Datum rest=make_list(remaining);//从第二条clause开始记录
            //(cond (else e ...)) → (begin e ...)，且必须是最后一条，满足条件则返回；否则报错退出
            if(is_named(test,"else")){
                if(clauses.size()!=1){
                    bad("cond: else must be the last clause");
                }
                if(clause.elements_.size()<2){
                    //else后面至少得有一个能计算的东西
                    bad("cond: else needs at least one expression");
                }
                std::vector<Datum> body;
                body.push_back(make_symbol("begin"));
                for(size_t i=1;i<clause.elements_.size();++i){
                    body.push_back(clause.elements_[i]);
                }
                return make_list(body);
            }
            //(cond (test))，没有结果式，测试为真时返回测试值本身
            //原理：新建别名，改写成 → let (<别名> (test)) (if <别名> <别名> rest)
            //这样先将(test)结果赋值给<别名>，避免重复计算test，然后利用if实现：如果test为真就返回test，否则继续后面的clause
            if(clause.elements_.size()==1){
                const Datum temporary=fresh_name(context,"tmp");//别名
                return make_list({make_symbol("let"),make_list({make_list({temporary,test})}),make_list({make_symbol("if"),temporary,temporary,rest})});
            }

            //(cond (test => proc))
            //规则：若test为真，把测试值交给proc，计算返回proc；否则跳过此句
            //原理：和上面那个一样，新建别名，改写成 → let (<别名> (test)) (if <别名> (proc <别名>) rest)

            //检查：符合格式(test => proc)
            if(clause.elements_.size()==3&&is_named(clause.elements_[1],"=>")){
                const Datum temporary=fresh_name(context,"tmp");//别名
                const Datum receiver=clause.elements_[2];
                return make_list({make_symbol("let"),make_list({make_list({temporary,test})}),make_list({make_symbol("if"),temporary,make_list({receiver,temporary}),rest})});
            }
            
            //普通分支，改写成：(if test (begin e ...) rest)
            
            std::vector<Datum> body;
            body.push_back(make_symbol("begin"));
            for(size_t i=1;i<clause.elements_.size();++i){
                body.push_back(clause.elements_[i]);
            }
            return make_list({make_symbol("if"),test,make_list(body),rest});
        }
        //(and test1 test2 ...) → (if test1 (and test2 ...) #f)
        //(and) → #t
        //注意：它只展开第一个test，且不会自己递归，这个问题在expand_form中解决
        Datum expand_and(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            //【dsh】外层必须是 proper list：(and #t . #f) 会把 . #f 静默丢掉，必须先拒绝
            if(form.dotted_){
                bad("and: expected a proper list");
            }
            if(form.elements_.size()==1){
                //(and) → #t
                return make_boolean(true);
            }
            if(form.elements_.size()==2){
                //(and test) → test
                return form.elements_[1];
            }
            //(and test1 test2 ...) → (if test1 (and test2 ...) #f)
            std::vector<Datum> rest;
            rest.push_back(make_symbol("and"));
            for(size_t i=2;i<form.elements_.size();++i){
                rest.push_back(form.elements_[i]);
            }
            return make_list({make_symbol("if"),form.elements_[1],make_list(rest),make_boolean(false)});
        }
        //(or test1 test2 ...) → (let (test#1 test1) (if test#1 test#1 (or test2 ...)))，别名避免重复求test1
        //(or) → #f
        //注意：它只展开第一个test，且不会自己递归，这个问题在expand_form中解决
        Datum expand_or(Context& context,const Datum& datum){
            const Sequence form=split_sequence(datum);
            //【dsh】外层必须是 proper list：(or #f . 1) 会把 . 1 静默丢掉，必须先拒绝
            if(form.dotted_){
                bad("or: expected a proper list");
            }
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
            //又是别名避免求值两次
            //(or test1 test2 ...) → (let (test#1 test1) (if test#1 test#1 (or test2 ...)))
            const Datum temporary=fresh_name(context,"tmp");
            return make_list({make_symbol("let"),make_list({make_list({temporary,form.elements_[1]})}),make_list({make_symbol("if"),temporary,temporary,make_list(rest)})});
        }
        //把一个datum展开到只剩核心语法并返回（非顶层）
        Datum expand_form(Context& context,const Datum& datum,int depth){
            if(depth>500){
                //避免递归过深
                bad("expression expands too deeply");
            }
            if(datum.getType()!=Datum_Type::D_Pair){
                //需要处理的一定都是pair，不是pair就不用处理
                return datum;
            }
            const Datum head=car_of(datum);
            if(head.getType()==Datum_Type::D_Symbol){
                //处理特殊symbol
                const std::string name=symbol_text(head);
                const auto macro=context.macros_.find(name);
                if(macro!=context.macros_.end()){
                    //宏名，改写
                    return expand_form(context,expand_macro(context,macro->second,datum),depth+1);
                }
                if(name=="quote"){
                    //不能动，返回
                    return datum;
                }
                if(name=="let"){
                    //调用改写let的函数
                    return expand_form(context,expand_let(context,datum),depth+1);
                }
                if(name=="letrec"){
                    //调用改写letrec的函数
                    return expand_form(context,expand_letrec(context,datum),depth+1);
                }
                if(name=="cond"){
                    //调用改写cond的函数
                    return expand_form(context,expand_cond(context,datum),depth+1);
                }
                if(name=="and"){
                    //调用改写and的函数
                    return expand_form(context,expand_and(context,datum),depth+1);
                }
                if(name=="or"){
                    //调用改写or的函数
                    return expand_form(context,expand_or(context,datum),depth+1);
                }
                if(name=="define-syntax"){
                    //这里为不是顶层，不允许定义宏
                    bad("define-syntax is only allowed at the top level");
                }
                const Sequence form=split_sequence(datum);
                if(name=="lambda"||name=="define"){
                    //lambda的binding和define的定义目标不能展开，但后面部分仍要展开
                    std::vector<Datum> result;
                    const size_t first_body=2;
                    for(size_t i=0;i<form.elements_.size()&&i<first_body;i++){
                        result.push_back(form.elements_[i]);
                    }
                    for(size_t i=first_body;i<form.elements_.size();i++){
                        result.push_back(expand_form(context,form.elements_[i],depth+1));
                    }
                    return rebuild(result,form.dotted_?form.tail_:make_nil());
                }
                //普通symbol也到后面一起处理
            }
            //处理普通输入，递归展开
            const Sequence form=split_sequence(datum);
            std::vector<Datum> result;
            result.reserve(form.elements_.size());
            for(const auto& element:form.elements_){
                result.push_back(expand_form(context,element,depth+1));
            }
            const Datum tail=form.dotted_?expand_form(context,form.tail_,depth+1):make_nil();
            return rebuild(result,tail);
        }
        //解析(define-syntax name
        //     (syntax-rules (literal ...)
        //                   (pattern template)
        //                    ...               ))
        //并返回宏
        //(这里只做形状检查，真正的匹配留给展开的时候)
        Macro parse_macro(const Datum& datum){
            const Sequence form=split_sequence(datum);
            //检查格式：(define-syntax <宏名称> (syntax-rules ...))
            if(form.dotted_||form.elements_.size()!=3){
                bad("define-syntax needs a name and a syntax-rules form");
            }
            if(form.elements_[1].getType()!=Datum_Type::D_Symbol){
                bad("define-syntax: the macro name must be a symbol");
            }
            
            //处理<宏名称>

            //返回的宏
            Macro macro;
            macro.name_=symbol_text(form.elements_[1]);//记入返回的宏
            const Sequence specification=split_sequence(form.elements_[2]);//记录了(syntax-rules ...)
            //检查格式：(syntax-rules (literals) (pattern template) ...)
            if(specification.dotted_||specification.elements_.size()<3||!is_named(specification.elements_[0],"syntax-rules")){
                bad("define-syntax: expected (syntax-rules (literals) (pattern template) ...)");
            }
            const Sequence literals=split_sequence(specification.elements_[1]);//记录了(literals)
            
            //处理literals
            
            //检查，要求properlist
            if(literals.dotted_){
                bad("syntax-rules: malformed literal list");
            }
            for(const auto& literal:literals.elements_){
                //检查格式：(symbol1 ...)
                if(literal.getType()!=Datum_Type::D_Symbol){
                    bad("syntax-rules: literals must be identifiers");
                }
                macro.literals_.push_back(symbol_text(literal));//记入返回的宏里
            }

            //处理(pattern template) ...

            for(size_t i=2;i<specification.elements_.size();++i){
                const Sequence rule=split_sequence(specification.elements_[i]);
                //检查格式：pattern(pair) template
                if(rule.dotted_||rule.elements_.size()!=2){
                    bad("syntax-rules: each rule must be (pattern template)");
                }
                if(rule.elements_[0].getType()!=Datum_Type::D_Pair){
                    bad("syntax-rules: a pattern must be a list");
                }
                //检查pattern格式：<宏名称> sth ...
                if(!is_named(car_of(rule.elements_[0]),macro.name_)){
                    bad("syntax-rules: a pattern must start with the macro name");
                }
                macro.rules_.push_back(Rule{rule.elements_[0],rule.elements_[1]});//记入返回的宏里
            }
            return macro;//返回宏
        }
    }
    //记录展开器的一些持久状态
    struct Expander::Impl{
        std::unordered_map<std::string,Macro> macros_;//<宏名称,宏的封装>
        std::vector<std::pair<std::string,std::string>> aliases_;//<别名,原始名>
        bool definition_section_open_=true;//当前阶段是否允许出现定义
        long long counter_=0;//生成别名共用的计数器
    };
    Expander::Expander():impl_(std::make_unique<Impl>()){}
    Expander::~Expander()=default;
    Expander::Expander(Expander&&) noexcept=default;
    Expander& Expander::operator=(Expander&&) noexcept=default;
    //展开一个顶层datum并返回
    //define-syntax本身不产生表达式，返回nullopt
    std::optional<Datum_Utility::Datum> Expander::expand_top_level(const Datum_Utility::Datum& datum){
        if(datum.getType()==Datum_Type::D_Pair&&is_named(car_of(datum),"define-syntax")){
            //如果是宏定义，记入impl并返回nullopt
            if(!impl_->definition_section_open_){
                bad("macro definitions must appear before the first expression");
            }
            Macro macro=parse_macro(datum);
            impl_->macros_[macro.name_]=std::move(macro);
            return std::nullopt;
        }
        //不是宏定义，递归调用expand_form，递归时不再允许定义
        impl_->definition_section_open_=false;
        Context context{impl_->macros_,impl_->aliases_,impl_->counter_};
        return expand_form(context,datum,0);
    }
    //把展开过程中的所有别名记入全局环境
    void Expander::register_aliases(Frame::CompileEnv& environment) const{
        for(const auto& alias:impl_->aliases_){
            environment.add_alias(alias.first,alias.second);
        }
        return;
    }
}
