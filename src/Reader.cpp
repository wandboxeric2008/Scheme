#include"Reader.h"
#include"Exception.h"
#include"DatumUtil.h"

#include<cctype>
#include<cstdint>
#include<stdexcept>
#include<string>
#include<vector>

namespace Lexer{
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
        return ((radix==2&&(ch=='1'||ch=='0'))||(radix==8&&ch>='0'&&ch<='7')||(radix==10&&CharSets::is_digit(ch))||(radix==16&&CharSets::is_hex_digit(ch)));
    }

    //将number转化为整数或有理数，非法则返回nullopt
    //返回的variant里，第一个分支是整数，第二个分支是(分子,分母)
    //进制前缀只认 #b/#o/#d/#x；有理数分母按无符号数解析，所以 1/-2 不合法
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

namespace Reader{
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

    namespace{
        //token的分隔符
        //除了CharSets里那套空白和括号，单引号、反引号、逗号也必须结束一个token：
        //否则 (a'b) 会把 a'b 整个读成一个符号，后面的 quote 就没了
        bool is_token_delimiter(int character){
            if(character==-1){
                return (true);
            }
            const char ch=static_cast<char>(character);
            return (Lexer::CharSets::is_delimiter(ch)||ch=='\''||ch=='`'||ch==',');
        }

        //统一的报错出口
        //[[noreturn]]告诉编译器这里一定抛异常，后面的分支就不用写return
        [[noreturn]] void fail(const std::string& message){
            throw SchemeException::Reader_Error(message);
        }

        //从首字符开始，一直读到分隔符或EOF，得到完整的token
        std::string read_token(CharStream& stream,char first){
            std::string token(1,first);
            while(!is_token_delimiter(stream.peek())){
                token.push_back(static_cast<char>(stream.get()));
            }
            return (token);
        }

        //把validNumber的结果转成Datum
        //variant的第一个分支是int，第二个分支是pair(分子,分母)
        Datum from_number(const std::variant<int,std::pair<int,int>>& number){
            if(const auto* integer=std::get_if<int>(&number)){
                return (Datum(std::make_shared<IntegerDatum>(*integer)));
            }
            return (Datum(std::make_shared<RationalNumberDatum>(std::get<std::pair<int,int>>(number))));
        }

        //读字符串，开头的双引号已经消费掉了
        //只认 \n \t \\ \" 四种转义，其他反斜杠序列一律报错；
        //读到EOF还没遇到右引号也报错，不能返回半截字符串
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
                        case 'n':{
                            value.push_back('\n');
                            break;
                        }
                        case 't':{
                            value.push_back('\t');
                            break;
                        }
                        case '\\':{
                            value.push_back('\\');
                            break;
                        }
                        case '"':{
                            value.push_back('"');
                            break;
                        }
                        default:{
                            fail("invalid escape sequence in string literal");
                        }
                    }
                    continue;
                }
                value.push_back(static_cast<char>(character));
            }
            return (Datum(std::make_shared<StringDatum>(value)));
        }

        //读字符字面量，# 已消费、\ 还在流里
        //按项目规范只支持单个ASCII字符：取一个字符后，后面必须紧跟分隔符，
        //所以 #\a 合法，#\space 报错；#\( 也合法，( 本身就是那个字符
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
            return (Datum(std::make_shared<CharacterDatum>(static_cast<char>(character))));
        }

        //读 # 开头的字面量，# 已消费
        //分三种：#\ 是字符、#t/#f 是布尔、#b/#o/#d/#x 是带进制的数
        //布尔后面必须跟分隔符，否则 #true 会被当成一个整体而漏过错误
        Datum read_hash(CharStream& stream){
            const int next=stream.peek();
            if(next==-1){
                fail("unexpected end of input after #");
            }
            const char ch=static_cast<char>(next);
            if(ch=='\\'){
                return (read_character(stream));
            }
            if(ch=='t'||ch=='f'){
                stream.get();
                if(!is_token_delimiter(stream.peek())){
                    fail("boolean literal must be followed by a delimiter");
                }
                return (Datum(std::make_shared<BooleanDatum>(ch=='t')));
            }
            if(ch=='b'||ch=='o'||ch=='d'||ch=='x'){
                stream.get();
                const std::string token="#"+read_token(stream,ch);
                const std::optional<std::variant<int,std::pair<int,int>>> number=Lexer::validNumber(token);
                if(!number){
                    fail("invalid radix number literal: "+token);
                }
                return (from_number(*number));
            }
            fail("unknown # syntax");
        }

        //读列表，左括号已经消费掉了
        //循环里每轮先跳过空白和注释，再按首字符分成三种情况：
        //右括号收尾、点号进入点对处理、其他情况读一个datum压进elements
        Datum read_list(CharStream& stream){
            std::vector<Datum> elements;
            while(true){
                if(!skip_space_and_comments(stream)){
                    fail("unexpected end of input inside a list");
                }
                const int next=stream.peek();
                if(next==')'){
                    stream.get();
                    return (make_list(elements));
                }
                if(next=='.'){
                    //点只在元素边界有意义，先看它是不是省略号
                    //... 是宏的重复标记，必须当成符号读进来；
                    //它也是唯一一个以点开头的合法标识符，所以这里可以特判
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
                        elements.push_back(Datum(std::make_shared<SymbolDatum>("...")));
                        continue;
                    }
                    //不是省略号，那它必须是一个孤立的点：后面得跟分隔符，
                    //(a .b) 这种点后直接接字符的，是坏token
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
                    //点后恰好读一个datum当尾部，读完必须直接遇到右括号，
                    //多一个元素就是 (a . b c) 这种错误
                    Datum tail=read_datum(stream);
                    if(!skip_space_and_comments(stream)){
                        fail("unexpected end of input after dotted tail");
                    }
                    if(stream.peek()!=')'){
                        fail("only one datum may follow the dot of a dotted list");
                    }
                    stream.get();
                    return (make_list_with_tail(elements,tail));
                }
                elements.push_back(read_datum(stream));
            }
        }

        //读一个普通原子
        //先按数字解析，失败再按符号解析，两个都不是就报错；
        //注意token是整体判断的，12abc 不能被拆成 12 和 abc
        Datum read_atom(CharStream& stream,int first){
            const std::string token=read_token(stream,static_cast<char>(first));
            const std::optional<std::variant<int,std::pair<int,int>>> number=Lexer::validNumber(token);
            if(number){
                return (from_number(*number));
            }
            if(Lexer::validSymbol(token)){
                return (Datum(std::make_shared<SymbolDatum>(token)));
            }
            fail("invalid token: "+token);
        }

        //读引号缩写，构造 (quote x) 这样的表
        //'x 读成 (quote x)，`x 读成 (quasiquote x)，,x 和 ,@x 同理
        Datum read_quote(CharStream& stream,const char* name){
            if(!skip_space_and_comments(stream)){
                fail(std::string("unexpected end of input after ")+name);
            }
            return (make_list({Datum(std::make_shared<SymbolDatum>(name)),read_datum(stream)}));
        }
    }

    //跳过空白和行注释，返回false表示已经到EOF
    //列表内部、顶层驱动都要用，所以放在Reader命名空间里公开
    //注意函数名不能叫 skip_trivia：oj_main.cpp 里有个同名局部函数，非限定调用会二义
    bool skip_space_and_comments(CharStream& stream){
        while(true){
            const int character=stream.peek();
            if(character==-1){
                return (false);
            }
            if(std::isspace(static_cast<unsigned char>(character))){
                stream.get();
                continue;
            }
            //分号开始行注释，一直吃到换行或EOF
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
            return (true);
        }
    }

    //返回字符流中下一个完整的datum
    //开头先跳过空白和注释；如果这里就已经EOF，说明调用者在没有datum时调用了它
    //然后按首字符分派，括号、引号、字符串、#、普通原子各走各的分支
    Datum read_datum(CharStream& stream){
        if(!skip_space_and_comments(stream)){
            fail("unexpected end of input");
        }
        const int character=stream.get();
        switch(character){
            case '(':{
                return (read_list(stream));
            }
            case ')':{
                fail("unexpected ')'");
            }
            case '\'':{
                return (read_quote(stream,"quote"));
            }
            case '`':{
                return (read_quote(stream,"quasiquote"));
            }
            case ',':{
                //逗号后面再看到@就是unquote-splicing，否则是unquote
                if(stream.peek()=='@'){
                    stream.get();
                    return (read_quote(stream,"unquote-splicing"));
                }
                return (read_quote(stream,"unquote"));
            }
            case '"':{
                return (read_string(stream));
            }
            case '#':{
                return (read_hash(stream));
            }
            default:{
                return (read_atom(stream,character));
            }
        }
    }
}
