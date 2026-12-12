#ifndef SCHEME_PRO_READER_H
#define SCHEME_PRO_READER_H

#include<iostream>
#include<optional>
#include<string>
#include<utility>
#include<variant>
#include"Datum.h"

namespace Lexer{
    //字符工具箱
    struct CharSets{
        public:
            //只提供工具函数，不允许创建对象
            CharSets()=delete;
            CharSets(const CharSets&)=delete;
            CharSets& operator=(const CharSets&)=delete;

            //工具函数

            [[nodiscard]]static bool is_initial(char ch);
            [[nodiscard]]static bool is_digit(char ch);
            [[nodiscard]]static bool is_hex_digit(char ch);
            [[nodiscard]]static bool is_special_subsequent(char ch);
            [[nodiscard]]static bool is_delimiter(char ch);
            [[nodiscard]]static bool is_peculiar_identifier(char ch);
    };
    bool validSymbol(const std::string& symbol_);
    std::optional< std::variant<int,std::pair<int,int>>> validNumber(const std::string& number);
    bool digit_check(size_t radix,char ch);
}
namespace Reader{
    using namespace Datum_Utility;
    //istream字符流的一层简单封装
    class CharStream{
        public:
            explicit CharStream(std::istream&);
            [[nodiscard]]int peek() const;
            int get();
        private:
            std::istream& in_;//输入流类型
            int line_=1;//当前行号
    };
    bool skip_space_and_comments(CharStream& stream);
    Datum read_datum(CharStream& stream);
}

#endif