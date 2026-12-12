#ifndef SCHEME_PRO_EXCEPTION_H
#define SCHEME_PRO_EXCEPTION_H

#include<optional>
#include<stdexcept>
#include<string>

namespace SchemeException{
    //标记程序处于哪个阶段
    enum class Position{
        Reader,
        Expander,
        Analyzer,
        Evaluator,
    };

    //继承runtime_error保证了两种错误类均能通过try-catch捕获

    //致命错误
    class Fatal_Error:public std::runtime_error{
        protected:
            std::optional<Position> position;//发生阶段
        public:
            Fatal_Error(const std::string&,std::optional<Position> ={});
    };
    //死循环
    class Infinite_Loop:public std::runtime_error{
        protected:
            std::optional<Position> position;//发生阶段
        public:
            Infinite_Loop(const std::string&,std::optional<Position> ={});
    };
    //reader错误
    //scheme→datum阶段
    //包括：遇到不符合预期的token、遇到无效的token、其它错误
    class Reader_Error:public std::runtime_error{
        protected:
            std::optional<Position> position;//发生阶段
        public:
            Reader_Error(const std::string&,std::optional<Position> ={});
    };
    class Unexpected_Token:public Reader_Error{
        using Reader_Error::Reader_Error;
    };
    class Invalid_Token:public Reader_Error{
        using Reader_Error::Reader_Error;
    };
    class Reading_Error:public Reader_Error{
        using Reader_Error::Reader_Error;
    };
    //analyzer错误
    //datum→语法树
    //包括：表达式形式错误、重复定义
    class Analyzer_Error:public std::runtime_error{
        protected:
            std::optional<Position> position;//发生阶段
        public:
            Analyzer_Error(const std::string&,std::optional<Position> ={});
    };
    class Incorrect_Form:public Analyzer_Error{
        using Analyzer_Error::Analyzer_Error;
    };
    class Double_Definition:public Analyzer_Error{
        using Analyzer_Error::Analyzer_Error;
    };
    //evaluator错误
    //语法树→结果
    //包括：求值阶段发生错误、求值阶段遇到不符合要求的数据结构
    class Evaluator_Error:public std::runtime_error{
        using std::runtime_error::runtime_error;
    };
    class Unexpected_Type:public Evaluator_Error{
        using Evaluator_Error::Evaluator_Error;
    };
    //expander错误
    //宏转译
    class Expander_Error:public std::runtime_error{
        using std::runtime_error::runtime_error;
    };
}

#endif