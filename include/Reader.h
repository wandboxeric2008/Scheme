#ifndef SCHEME_PRO_READER_H
#define SCHEME_PRO_READER_H

#include<iostream>
#include<optional>
#include<string>
#include<utility>
#include<variant>
#include"Datum.h"

namespace Lexer{
    /**
     * @brief 字符集判断工具。
     * 这里集中定义词法分析用到的字符分类函数，保证标识符、数字和其他token
     * 的合法性判断符合Scheme的语法规则。
     */
    struct CharSets{
        public:
            CharSets()=delete;
            CharSets(const CharSets&) = delete;
            CharSets& operator=(const CharSets&) = delete;

            [[nodiscard]]static bool is_initial(char ch);
            [[nodiscard]]static bool is_digit(char ch);
            [[nodiscard]]static bool is_hex_digit(char ch);
            [[nodiscard]]static bool is_special_subsequent(char ch);
            [[nodiscard]]static bool is_delimiter(char ch);
            [[nodiscard]]static bool is_peculiar_identifier(char ch);
    };
    /**
     * @brief 下面三个函数负责校验符号和数字，并把数字token解析成具体的值。
     */
    bool validSymbol(const std::string& symbol);
    std::optional< std::variant<int,std::pair<int,int>>> validNumber(const std::string& number);
    bool digit_check(size_t radix,char ch);
}
namespace Reader{
    using namespace Datum_Utility;

    /**
     * @brief 字符流，对istream做一层简单封装。
     * 它记住了当前行号，并提供peek和get两个操作。
     * Reader用它逐个字符地读源码，再拼成Datum。
     * @method peek() 看一眼下一个字符，但不消费它。
     * @method get() 消费并返回下一个字符，遇到换行时把行号加一。
     */
    class CharStream{
        public:
            explicit CharStream(std::istream&);
            [[nodiscard]]int peek() const;
            int get();
        private:
            std::istream& in_;
            int line_=1;
    };

    //跳过空白和行注释，返回false表示已经到输入结尾
    //read_datum内部会自己调用它；顶层驱动用它的返回值判断该不该继续读，
    //这样就不用靠捕获异常来区分"读完了"和"读错了"
    bool skip_space_and_comments(CharStream& stream);

    //从字符流里读一个完整的datum，剩下的字符留给下一次调用
    Datum read_datum(CharStream& stream);

}
#endif
