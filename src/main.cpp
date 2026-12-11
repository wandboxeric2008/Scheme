//加分项选择：A——尾递归
//尾调用以 EvalResult::TailCall 的形式往上返回，由 Evaluator::evaluate 和 Evaluator::apply
//里的蹦床就地重新分派，所以尾递归和互尾递归都不会随着调用次数增长C++调用栈
#include"Analyzer.h"
#include"DatumUtil.h"
#include"Evaluator.h"
#include"Expander.h"
#include"Reader.h"

#include<iostream>
#include<memory>
#include<string>

#if defined(__unix__)||defined(__APPLE__)
#include<unistd.h>
#endif

namespace{
    using namespace Datum_Utility;

    //判断标准输入是不是终端
    //是终端才打印提示符，否则从文件或管道读入时会污染输出，
    //OJ和测试脚本都是直接喂输入，不能看到 "> "
    bool stdin_is_interactive(){
#if defined(__unix__)||defined(__APPLE__)
        return (::isatty(::fileno(stdin))!=0);
#else
        return (false);
#endif
    }

    //错误信息写到stderr，方案值仍然走stdout
    void report(const std::exception& error){
        std::cerr<<"Error: "<<error.what()<<'\n';
    }
}

int main(){
    //编译期环境登记名字，运行时环境装原语，两边顺序必须一致。
    //这一步只做一次，后面所有输入共用同一套环境，所以define的变量能留到下一行。
    //两个环境都不能放在循环里重建：重建一次，之前define的名字和值就都没了，
    //而且新名字的槽位会从头开始，和已经分析过的AST对不上
    Frame::CompileEnv compile_environment;
    std::shared_ptr<Frame::Env> environment;
    try{
        environment=Evaluator::make_global_environment(compile_environment);
    }
    catch(const std::exception& error){
        report(error);
        return 1;
    }

    //展开器也要跨输入保留，否则宏定义活不过一个datum
    Expander::Expander expander;
    Reader::CharStream input(std::cin);
    const bool interactive=stdin_is_interactive();

    while(true){
        if(interactive){
            std::cout<<"> "<<std::flush;
        }
        //先跳空白和注释，顺便判断是不是读完了
        //这样能把"正常结束"和"读取出错"分开，不用靠异常来区分
        if(!Reader::skip_space_and_comments(input)){
            break;
        }

        Datum datum=make_nil();
        try{
            datum=Reader::read_datum(input);
        }
        catch(const std::exception& error){
            report(error);
            //读坏一个datum不能把整个会话结束掉：
            //丢掉这一行剩下的内容，继续读下一条。
            //之所以按行丢而不是按datum丢，是因为Reader出错时已经不知道
            //自己停在哪个结构里了，强行按datum同步很容易越跳越乱
            int character=-1;
            while((character=input.peek())!=-1&&character!='\n'){
                input.get();
            }
            if(character=='\n'){
                input.get();
            }
            continue;
        }

        //展开、分析、求值三个阶段的异常都在这里接住
        //一条表达式出错只输出一条错误信息，循环继续处理后面的输入
        try{
            const std::optional<Datum> expanded=expander.expand_top_level(datum);
            if(!expanded){
                continue;
            }
            expander.register_aliases(compile_environment);

            const AST::ASTNode ast=Analyzer::analyze(*expanded,compile_environment);
            const Datum value=Evaluator::evaluate(*ast.get(),*environment,true);
            //define、set!、write这些返回Void，不打印；其他值按可读表示打印一行。
            //这里判断的是值本身而不是语法：一条if表达式也可能返回Void（没写else），
            //同样不应该在交互里刷出一行#<void>
            if(value.getType()!=Datum_Type::D_Void){
                value.base->write(std::cout);
                std::cout<<'\n';
            }
        }
        catch(const std::exception& error){
            report(error);
        }
    }
    return 0;
}
