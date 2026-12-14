#include "Analyzer.h"
#include "Evaluator.h"
#include "Expander.h"
#include "Reader.h"
#include "DatumUtil.h"
#include <cctype>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace{
    using namespace Datum_Utility;
    //跳过最前的空格和注释，返回true
    //读到末尾则返回false
    bool skip_trivia(Reader::CharStream& input){
        while(input.peek()!=EOF){
            const int character=input.peek();
            if(std::isspace((unsigned char)character)){
                input.get();
            }
            else if(character==';'){
                while(input.peek()!=EOF&&input.get()!='\n'){}
            }
            else{
                return true;
            }
        }
        return false;
    }
    //读下一个datum，返回true
    //读到末尾则返回false
    bool read_next(Reader::CharStream& input,Datum& value){
        if(!skip_trivia(input)){
            return false;
        }
        value=Reader::read_datum(input);
        return true;
    }
    //输出"ERROR\n"
    void write_error(){
        std::cout<<"ERROR\n";
    }
    //【dsh】顶层 begin 拆成若干顶层形式（R5RS 顶层 begin 语义），返回 true 表示已拆分
    //【dsh】只拆 proper list 且至少有一个子式的 begin；点对 begin、空 begin 留给 Analyzer 报错
    bool splice_begin(const Datum& datum,std::vector<Datum>& out){
        if(!is_pair(datum)){
            return false;
        }
        const Datum head=car_of(datum);
        if(!is_symbol(head)||symbol_text(head)!="begin"){
            return false;
        }
        std::vector<Datum> items;
        if(!list_to_vector(datum,items)){
            return false;
        }
        if(items.size()<2){
            return false;
        }
        for(size_t i=1;i<items.size();++i){
            if(!splice_begin(items[i],out)){
                out.push_back(items[i]);
            }
        }
        return true;
    }
    //从输入流中读出Datum并打印出来
    //若没有读到任何表达式，或读取过程中发生异常，就输出错误信息
    void run_reader(Reader::CharStream& input){
        bool read_any=false;
        try{
            Datum value(NilAccessor::nil_datum());
            while(read_next(input,value)){
                value.base->write(std::cout);
                std::cout<<'\n';
                read_any=true;
            }
            if(!read_any){
                write_error();
            }
        } catch (const std::exception&) {
            write_error();
        }
    }
    //逐个读取并 → datum → AST
    //然后检查AST是否合法
    //合法就输出OK，否则就输出错误信息
    void run_analyzer(Reader::CharStream& input){
        Frame::CompileEnv environment;
        //准备好环境
        for(const std::string name:{"+","-","*","/","=","<",">","<=",">=","cons","car","cdr","list","null?","pair?","list?","not","boolean?","number?","symbol?","eq?","equal?","write","newline"}){
            environment.add(name);
        }
        try{
            Datum source(NilAccessor::nil_datum());
            while(read_next(input,source)){
                try{
                    Analyzer::analyze(source, environment);
                    std::cout<<"OK\n";
                }
                catch(const std::exception&){
                    write_error();
                }
            }
        }
        catch(const std::exception&){
            write_error();
        }
    }
    //从输入流读取，宏展开、语法分析、求值，最后输出求值结果
    void run_evaluator(Reader::CharStream& input,bool use_expander){
        Frame::CompileEnv compile_environment;
        std::shared_ptr<Frame::Env> environment;
        try{
            environment=Evaluator::make_global_environment(compile_environment);
        }
        catch(const std::exception&){
            write_error();
            return;
        }
        Expander::Expander expander;
        try{
            Datum source(NilAccessor::nil_datum());
            while(read_next(input, source)){
                try{
                    Datum expression=source;
                    if(use_expander){
                        auto expanded=expander.expand_top_level(source);
                        if(!expanded){
                            continue;
                        }
                        expander.register_aliases(compile_environment);
                        expression=*expanded;
                    }
                    //【dsh】顶层 begin 拆成多个顶层形式，逐个分析、求值、输出（R5RS 顶层 begin 语义）
                    std::vector<Datum> forms;
                    if(!splice_begin(expression,forms)){
                        forms.push_back(expression);
                    }
                    for(const Datum& form:forms){
                        try{
                            const auto ast=Analyzer::analyze(form,compile_environment);
                            const auto value=Evaluator::evaluate(*ast.get(),*environment,true);
                            if(value.getType()!=Datum_Type::D_Void){
                                value.base->write(std::cout);
                                std::cout<<'\n';
                            }
                        }
                        catch(const std::exception&){
                            //【dsh】每个拆出的顶层形式独立处理，出错输出 ERROR 后继续
                            write_error();
                        }
                    }
                }
                catch(const std::exception&){
                    write_error();
                }
            }
        }
        catch(const std::exception&){
            write_error();
        }
    }
}
int main(){
    //根据测试的输入模式，返回相应函数的结果
    std::string mode;
    if(!std::getline(std::cin,mode)){
        write_error();
        return 0;
    }
    if(!mode.empty()&&mode.back()=='\r'){
        mode.pop_back();
    }
    Reader::CharStream input(std::cin);
    if(mode=="READER"){
        run_reader(input);
    }
    else if(mode=="ANALYZER"){
        run_analyzer(input);
    }
    else if(mode=="EVALUATOR"){
        run_evaluator(input,false);
    }
    else if(mode=="INTEGRATION"){
        run_evaluator(input,true);
    }
    else write_error();
    return 0;
}
