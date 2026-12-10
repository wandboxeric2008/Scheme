#include"Reader.h"
#include"Exception.h"
#include"DatumUtil.h"

#include<cctype>
#include<cstdint>
#include<stdexcept>
#include<string>
#include<vector>

namespace Lexer {
    //判断symbol是否为标识符
    bool validSymbol(const std::string& symbol){
        if(symbol=="+"||symbol=="-"||symbol=="..."){
            return true;
        }
        if(symbol.empty()||!CharSets::is_initial(symbol[0])){
            return false;
        }
        for(size_t i=1;i<=symbol.size()-1;i++){
            if(!CharSets::is_special_subsequent(symbol[i])){
                return false;
            }
        }
        return true;
    }

    //判断ch是否为一个数字
    bool CharSets::is_digit(char ch){
        return (ch>='0'&&ch<='9');
    }

    //判断ch是否为十六进制数的一位
    bool CharSets::is_hex_digit(char ch){
        return (is_digit(ch)||(ch>='a'&&ch<='f')||(ch>='A'&&ch<='F'));
    }

    //判断ch是否符合普通标识符的首字符的规则
    bool CharSets::is_initial(char ch){
        return ((ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||ch=='!'||ch=='$'||ch=='%'||ch=='&'||ch=='*'||ch=='/'||ch==':'||ch=='<'||ch=='='||ch=='>'||ch=='?'||ch=='^'||ch=='_'||ch=='~');
    }

    //判断ch是否符合普通标识符的非首字符的规则
    bool CharSets::is_special_subsequent(char ch){
        return (is_initial(ch)||(ch>='0'&&ch<='9')||ch=='+'||ch=='-'||ch=='.'||ch=='@');
    }

    //判断ch是否为单字符的特殊标识符
    bool CharSets::is_peculiar_identifier(char ch){
        return (ch=='+'||ch=='-');
    }

    //判断ch是否为token的分隔符
    bool CharSets::is_delimiter(char ch){
        return (ch==' '||ch=='\n'||ch=='\t'||ch=='\r'||ch=='('||ch==')'||ch=='"'||ch==';');
    }

    //判断ch是否为radix进制的一位
    bool digit_check(size_t radix,char ch){
        return ((radix==2&&(ch=='1'||ch=='0'))||
                (radix==8&&ch>='0'&&ch<='7')||
                (radix==10&&CharSets::is_digit(ch))||
                (radix==16&&CharSets::is_hex_digit(ch)));
    }

    //将number转化为整数或有理数，非法则返回nullopt
    std::optional<std::variant<int,std::pair<int,int>>> validNumber(const std::string& number){
        if(number.empty()){
            return std::nullopt;
        }
        size_t sizeofnumber=number.size(),position=0;
        long long radix=10;
        if(sizeofnumber>=3&&number[0]=='#'){
            position=2;
            switch(number[1]){
                case 'b':{
                    radix=2;
                    break;
                }
                case 'o':{
                    radix=8;
                    break;
                }
                case 'd':{
                    break;
                }
                case 'x':{
                    radix=16;
                    break;
                }
                default:{
                    return std::nullopt;
                }
            }
        }
        bool signiture=true;
        if(number[position]=='-'){
            signiture=false,position++;
        }
        else if(number[position]=='+'){
            position++;
        }
        if(position==sizeofnumber){
            return std::nullopt;
        }
        long long value=0;
        bool notrational=true;
        size_t qq=position;
        long long limit=signiture?INT32_MAX:-(long long)INT32_MIN;
        while(position<=sizeofnumber-1){
            if(notrational){
                if(digit_check(radix,number[position])){
                    value=radix*value+(CharSets::is_digit(number[position])?(number[position]-'0'):(number[position]>='a'?(number[position]-'a'+10):(number[position]-'A'+10)));
                    if(value>limit){
                        return std::nullopt;
                    }
                }
                else if(number[position]=='/'){
                    if(qq==position){
                        return std::nullopt;
                    }
                    notrational=false;
                }
                else{
                    return std::nullopt;
                }
            }
            if(!notrational){
                position++,radix=10;
                if(sizeofnumber-1>=position+2&&number[position]=='#'){
                    switch(number[position+1]){
                        case 'b':{
                            radix=2;
                            break;
                        }
                        case 'o':{
                            radix=8;
                            break;
                        }
                        case 'd':{
                            break;
                        }
                        case 'x':{
                            radix=16;
                            break;
                        }
                        default:{
                            return std::nullopt;
                        }
                    }
                    position+=2;
                }
                if(position==sizeofnumber){
                    return std::nullopt;
                }
                long long value2=0;
                while(position<=sizeofnumber-1){
                    if(digit_check(radix,number[position])){
                        value2=radix*value2+(CharSets::is_digit(number[position])?(number[position]-'0'):(number[position]>='a'?(number[position]-'a'+10):(number[position]-'A'+10)));
                        if(value2>INT32_MAX){
                            return std::nullopt;
                        }
                    }
                    else{
                        return std::nullopt;
                    }
                    position++;
                }
                if(value2==0){
                    return std::nullopt;
                }
                return std::pair{signiture?(int)value:(int)(-value),(int)value2};
            }
            position++;
        }
        return signiture?(int)value:(int)(-value);
    }
}

namespace Reader {
    CharStream::CharStream(std::istream& input):in_(input){}

    //返回字符流的下一个字符的asc
    //若到达结尾，则返回EOF
    int CharStream::peek() const{
        return in_.peek();
    }

    //返回字符流的下一个字符的asc并将其消耗
    //若到达结尾，则返回EOF
    int CharStream::get(){
        const int character=in_.get();
        if(character=='\n'){
            line_++;
        }
        return character;
    }

    namespace {
        /*
         * Token delimiters. Besides the whitespace/bracket set from Lexer::CharSets,
         * the reader abbreviations ' ` , also end a token: in (a'b) the quote must not
         * be swallowed by the symbol `a'b`.
         */
        bool is_token_delimiter(int character){
            if(character==-1){
                return true;
            }
            const char ch=static_cast<char>(character);
            return Lexer::CharSets::is_delimiter(ch)||ch=='\''||ch=='`'||ch==',';
        }

        [[noreturn]] void fail(const std::string& message){
            throw SchemeException::Reader_Error(message);
        }

        std::string read_token(CharStream& stream,char first){
            std::string token(1,first);
            while(!is_token_delimiter(stream.peek())){
                token.push_back(static_cast<char>(stream.get()));
            }
            return token;
        }

        Datum from_number(const std::variant<int,std::pair<int,int>>& number){
            if(const auto* integer=std::get_if<int>(&number)){
                return Datum(new IntegerDatum(*integer));
            }
            return Datum(new RationalNumberDatum(std::get<std::pair<int,int>>(number)));
        }

        Datum read_string(CharStream& stream){
            std::string value;
            while(true){
                const int character=stream.get();
                if(character==-1){
                    fail("unterminated string literal");
                }
                if(character=='"'){
                    break;
                }
                if(character=='\\'){
                    const int escaped=stream.get();
                    if(escaped==-1){
                        fail("unterminated escape sequence in string literal");
                    }
                    switch(escaped){
                        case 'n': value.push_back('\n'); break;
                        case 't': value.push_back('\t'); break;
                        case '\\': value.push_back('\\'); break;
                        case '"': value.push_back('"'); break;
                        default: fail("invalid escape sequence in string literal");
                    }
                    continue;
                }
                value.push_back(static_cast<char>(character));
            }
            return Datum(new StringDatum(value));
        }

        // The '#' and the '\' of "#\" are still in the stream.
        Datum read_character(CharStream& stream){
            if(stream.get()!='\\'){
                fail("invalid character literal");
            }
            const int character=stream.get();
            if(character==-1){
                fail("character literal has no character after #\\");
            }
            if(!is_token_delimiter(stream.peek())){
                fail("character literal must hold exactly one character");
            }
            return Datum(new CharacterDatum(static_cast<char>(character)));
        }

        // The '#' of "#t"/"#x.." has been consumed.
        Datum read_hash(CharStream& stream){
            const int next=stream.peek();
            if(next==-1){
                fail("unexpected end of input after #");
            }
            const char ch=static_cast<char>(next);
            if(ch=='\\'){
                return read_character(stream);
            }
            if(ch=='t'||ch=='f'){
                stream.get();
                if(!is_token_delimiter(stream.peek())){
                    fail("boolean literal must be followed by a delimiter");
                }
                return Datum(new BooleanDatum(ch=='t'));
            }
            if(ch=='b'||ch=='o'||ch=='d'||ch=='x'){
                stream.get();
                const std::string token="#"+read_token(stream,ch);
                const auto number=Lexer::validNumber(token);
                if(!number){
                    fail("invalid radix number literal: "+token);
                }
                return from_number(*number);
            }
            fail("unknown # syntax");
        }

        Datum read_list(CharStream& stream){
            std::vector<Datum> elements;
            while(true){
                if(!skip_space_and_comments(stream)){
                    fail("unexpected end of input inside a list");
                }
                const int next=stream.peek();
                if(next==')'){
                    stream.get();
                    return make_list(elements);
                }
                if(next=='.'){
                    // A dot is only special at an element boundary. "..." is the macro
                    // ellipsis and stays a symbol; any other ".foo" is a broken token.
                    stream.get();
                    if(stream.peek()=='.'){
                        stream.get();
                        if(stream.peek()!='.'){
                            fail("invalid token starting with a dot");
                        }
                        stream.get();
                        if(!is_token_delimiter(stream.peek())){
                            fail("invalid token starting with a dot");
                        }
                        elements.push_back(Datum(new SymbolDatum("...")));
                        continue;
                    }
                    if(!is_token_delimiter(stream.peek())){
                        fail("invalid token starting with a dot");
                    }
                    if(elements.empty()){
                        fail("dot cannot appear before the first list element");
                    }
                    if(!skip_space_and_comments(stream)){
                        fail("unexpected end of input after dot");
                    }
                    if(stream.peek()==')'){
                        fail("dot must be followed by exactly one datum");
                    }
                    Datum tail=read_datum(stream);
                    if(!skip_space_and_comments(stream)){
                        fail("unexpected end of input after dotted tail");
                    }
                    if(stream.peek()!=')'){
                        fail("only one datum may follow the dot of a dotted list");
                    }
                    stream.get();
                    return make_list_with_tail(elements,tail);
                }
                elements.push_back(read_datum(stream));
            }
        }

        Datum read_atom(CharStream& stream,int first){
            const std::string token=read_token(stream,static_cast<char>(first));
            const auto number=Lexer::validNumber(token);
            if(number){
                return from_number(*number);
            }
            if(Lexer::validSymbol(token)){
                return Datum(new SymbolDatum(token));
            }
            fail("invalid token: "+token);
        }

        Datum read_quote(CharStream& stream,const char* name){
            if(!skip_space_and_comments(stream)){
                fail(std::string("unexpected end of input after ")+name);
            }
            return make_list({Datum(new SymbolDatum(name)),read_datum(stream)});
        }
    }

    bool skip_space_and_comments(CharStream& stream){
        while(true){
            const int character=stream.peek();
            if(character==-1){
                return false;
            }
            if(std::isspace(static_cast<unsigned char>(character))){
                stream.get();
                continue;
            }
            if(character==';'){
                stream.get();
                while(true){
                    const int comment=stream.get();
                    if(comment==-1||comment=='\n'){
                        break;
                    }
                }
                continue;
            }
            return true;
        }
    }

    //返回字符流中下一个完整的datum
    Datum read_datum(CharStream& stream){
        if(!skip_space_and_comments(stream)){
            fail("unexpected end of input");
        }
        const int character=stream.get();
        switch(character){
            case '(':
                return read_list(stream);
            case ')':
                fail("unexpected ')'");
            case '\'':
                return read_quote(stream,"quote");
            case '`':
                return read_quote(stream,"quasiquote");
            case ',':
                if(stream.peek()=='@'){
                    stream.get();
                    return read_quote(stream,"unquote-splicing");
                }
                return read_quote(stream,"unquote");
            case '"':
                return read_string(stream);
            case '#':
                return read_hash(stream);
            default:
                return read_atom(stream,character);
        }
    }
}
