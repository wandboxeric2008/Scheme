/*
选项 A：尾递归
**要求：**支持 proper tail recursion：尾位置上的自递归和相互递归不随调用次数增长 C++ 调用栈，结果和副作用保持正确。

**验收：**分别运行至少 1,000,000 次尾调用的自递归和相互递归程序，检查返回值及副作用，不得栈溢出；分别比较 100,000 次和 1,000,000 次调用，确认调用栈空间不随次数增长。包含 if、begin 和宏展开后的尾位置。 Hint：尾调用优化可在 Evaluator 中实现，目前的架构是留好接口实现的，你需要的知识在 R5Rs文档的Tail Recursion部分
*/
/*
选项 C: Be A Contributor!
这个项目由我重构，个人能力有限，但是大家学习了git！任何地方的理解、文稿、代码、编译、运行、调试、测试等问题都可以向我提出，如果确实出现错误，可以考虑向我提出并且向仓库正确提交PullRequest，每个正确发送且我确认收到的PR获得2分
*/
#include"Analyzer.h"
#include"DatumUtil.h"
#include"Evaluator.h"
#include"Expander.h"
#include"Reader.h"
#include<iostream>
#include<memory>
#include<string>

//尾调用以EvalResult::TailCall形式返回，由Evaluator::evaluate、Evaluator::apply的蹦床机制，重新分派循环代替递归

//defined(name)会返回判断是否定义了名称为name的宏
//如果当前系统是Unix或Apple系统，就引入头文件<unistd.h>
//windows则没有此头文件，详情见bool stdin_is_interactive()
#if defined(__unix__)||defined(__APPLE__)
    #include<unistd.h>
#endif

namespace{
    using namespace Datum_Utility;
    //判断标准输入是否来自终端（手动输入）
    //例如windows系统输入就会返回false，从文件或管道输入也会返回false
    bool stdin_is_interactive(){
        #if defined(__unix__)||defined(__APPLE__)
            //::表示从全局命名空间查找函数
            //fileno用来获取一个标准I/O流对应的底层文件描述符
            //isatty用来判断传入的文件描述符是否连接到终端，是则返回非0值，否则返回0
            return ::isatty(::fileno(stdin))!=0;
        #else
            return false;
        #endif
    }
    //将错误信息写到err
    void report(const std::exception& error){
        //将报错与正常输出区分开，避免它们混在一起
        //例如后续运行程序时可将stdout重定向到一个txt文件，那么报错仍在终端，实现了分开
        std::cerr<<"Error: "<<error.what()<<'\n';
    }
}
int main(){
    
    //建立全局环境，这样define等信息才能持久
    
    Frame::CompileEnv compile_environment;
    std::shared_ptr<Frame::Env> environment;
    try{
        environment=Evaluator::make_global_environment(compile_environment);
    }
    catch(const std::exception& error){
        report(error);
        return 1;
    }

    //建立展开器，这样宏定义等才能持久

    Expander::Expander expander;
    Reader::CharStream input(std::cin);
    const bool interactive=stdin_is_interactive();
    while(1){
        //- 若来自终端手动输入，则输入前有"> "，代表交互式输入
        //- 否则，输入前不加"> "，否则时会污染输出
        if(interactive){
            //flush：强制把输出缓冲区中尚未真正输出的内容刷新到目标位置
            //确保用户立刻看到"> "
            std::cout<<"> "<<std::flush;
        }
        //先跳空白和注释，顺便判断是不是读完了
        //这样能区分正常结束和读取出错
        if(!Reader::skip_space_and_comments(input)){
            break;
        }
        Datum datum=make_nil();//全场唯一nil
        try{
            datum=Reader::read_datum(input);
        }
        catch(const std::exception& error){
            report(error);
            //读到一个非法datum，不能直接结束整个程序，而是丢掉这一行剩下的内容，继续读下一条
            //之所以按行丢而不是按datum丢，是因为Reader出错时已经不知道自己停在哪个结构里了
            //如果要按照datum同步，很容易跳乱
            int character=EOF;
            //跳过这一行以及行末的"\n"
            while((character=input.peek())!=-1&&character!='\n'){
                input.get();
            }
            if(character=='\n'){
                input.get();
            }
            //继续读下一条
            continue;
        }
        //展开、分析、求值
        //三个阶段的异常都在这里接收
        //一条表达式出错只输出一条错误信息，循环继续处理后面的输入
        try{
            const std::optional<Datum> expanded=expander.expand_top_level(datum);
            if(!expanded){
                //宏定义的话只需记录过就行，跳到下一个
                continue;
            }
            expander.register_aliases(compile_environment);
            const AST::ASTNode ast=Analyzer::analyze(*expanded,compile_environment);
            const Datum value=Evaluator::evaluate(*ast.get(),*environment,true);
            //返回Void就不打印，其他值按可读表示打印一行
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
