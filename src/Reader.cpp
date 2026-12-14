#include"Reader.h"
#include"Exception.h"
#include"DatumUtil.h"
#include<cctype>
#include<cstdint>
#include<stdexcept>
#include<string>
#include<vector>

namespace Lexer{
    //判断symbol_的token类型是否为symbol
    bool validSymbol(const std::string& symbol_){
        if(symbol_=="+"||symbol_=="-"||symbol_=="..."){
            return true;
        }
        if(symbol_.empty()||!CharSets::is_initial(symbol_[0])){
            return false;
        }
        for(size_t i=1;i<=symbol_.size()-1;i++){
            if(!CharSets::is_special_subsequent(symbol_[i])){
                return false;
            }
        }
        return true;
    }
    //判断ch是否为一个数字（0~9）
    bool CharSets::is_digit(char ch){
        return ch>='0'&&ch<='9';
    }
    //判断ch是否为十六进制数的一位
    bool CharSets::is_hex_digit(char ch){
        return is_digit(ch)||(ch>='a'&&ch<='f')||(ch>='A'&&ch<='F');
    }
    //判断ch是否符合普通symbol的首字符规则
    bool CharSets::is_initial(char ch){
        return (ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||ch=='!'||ch=='$'||ch=='%'||ch=='&'||ch=='*'||ch=='/'||ch==':'||ch=='<'||ch=='='||ch=='>'||ch=='?'||ch=='^'||ch=='_'||ch=='~';
    }
    //判断ch是否符合普通symbol非首字符的规则
    bool CharSets::is_special_subsequent(char ch){
        return is_initial(ch)||(ch>='0'&&ch<='9')||ch=='+'||ch=='-'||ch=='.'||ch=='@';
    }
    //判断ch是否为单字符的特殊symbol
    bool CharSets::is_peculiar_identifier(char ch){
        return ch=='+'||ch=='-';
    }
    //判断ch是否为token的分隔符
    bool CharSets::is_delimiter(char ch){
        return ch==' '||ch=='\n'||ch=='\t'||ch=='\r'||ch=='('||ch==')'||ch=='"'||ch==';';
    }
    //判断ch是否为radix进制的一位
    bool digit_check(size_t radix,char ch){
        return (radix==2&&(ch=='1'||ch=='0'))||(radix==8&&ch>='0'&&ch<='7')||(radix==10&&CharSets::is_digit(ch))||(radix==16&&CharSets::is_hex_digit(ch));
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

namespace Reader{
    //CharStream的构造函数，根据输入流类型input构造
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
        //与peek做区分
        //get会消耗字符，因此需要检查是否进入下一行
        //peek仅偷看不消耗，因此无需为换行操心
        if(character=='\n'){
            line_++;
        }
        return character;
    }
    namespace{
        //判断asc为character的char是否为分隔符
        //分隔符：空格、括号、单引号、反引号、逗号
        //注意：“,@”也会返回true，由read_datum解决
        bool is_token_delimiter(int character){
            //character为EOF也算分隔符，否则最后一个token无法读出
            return (character==EOF)||(Lexer::CharSets::is_delimiter((char)character))||(character==(int)'\'')||(character==(int)'`')||(character==(int)',');
        }
        //统一的报错出口
        //[[noreturn]]告诉编译器这里一定抛异常，后面的分支就不用写return
        [[noreturn]] void fail(const std::string& message){
            throw SchemeException::Reader_Error(message);
            return;
        }
        //从首字符char开始，沿字符串流stream一直读到分隔符或EOF，返回完整的token
        std::string read_token(CharStream& stream,char first){
            std::string token(1,first);
            while(!is_token_delimiter(stream.peek())){
                token.push_back((int)stream.get());
            }
            return token;
        }
        //把validNumber的结果转成Datum并返回
        Datum from_number(const std::variant<int,std::pair<int,int>>& number){
            //get_if<T>(&variant_)用于判断variant是否保存着类型为T的变量
            //是，则返回该变量的地址（指针）
            //否，则返回nullptr
            if(const int* integer=std::get_if<int>(&number)){
                return Datum(std::make_shared<IntegerDatum>(*integer));
            }
            return Datum(std::make_shared<RationalNumberDatum>(std::get<std::pair<int,int>>(number)));
        }
        //读出完整的token-string并返回
        //注意：开头的双引号已被消耗
        //只认 \n \t \\ \" 四种转义，其他反斜杠均报错
        //读到EOF还没遇到右引号也报错
        //字符串内部的分号、括号都是看作普通字符
        Datum read_string(CharStream& stream){
            std::string value;
            while(1){
                const int character=stream.get();
                if(character==EOF){
                    fail("unterminated string literal");
                }
                if(character=='"'){
                    break;
                }
                if(character=='\\'){
                    const int escaped=stream.get();
                    if(escaped==EOF){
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
                value.push_back((char)character);
            }
            return Datum(std::make_shared<StringDatum>(value));
        }
        //读出字符串流stream中下一个完整的character并返回
        //非法则报错
        //注意：stream中“#”已消耗，“\\”未消耗
        Datum read_character(CharStream& stream){
            if(stream.get()!='\\'){
                fail("invalid character literal");
            }
            const int character=stream.get();
            if(character==EOF){
                fail("character literal has no character after #\\");
            }
            if(!is_token_delimiter(stream.peek())){
                fail("character literal must hold exactly one character");
            }
            return Datum(std::make_shared<CharacterDatum>((char)character));
        }
        //读出完整的#开头的字面量并返回
        //包括：#\<character>、#t/#f、#b/#o/#d/#x
        //非法则报错
        //注意：#已消耗
        Datum read_hash(CharStream& stream){
            const int next=stream.peek();
            if(next==EOF){
                fail("unexpected end of input after #");
            }
            const char ch=(char)next;
            if(ch=='\\'){
                return read_character(stream);
            }
            if(ch=='t'||ch=='f'){
                stream.get();
                if(!is_token_delimiter(stream.peek())){
                    fail("boolean literal must be followed by a delimiter");
                }
                return Datum(std::make_shared<BooleanDatum>(ch=='t'));
            }
            if(ch=='b'||ch=='o'||ch=='d'||ch=='x'){
                stream.get();
                const std::string token="#"+read_token(stream,ch);
                const std::optional<std::variant<int,std::pair<int,int>>> number=Lexer::validNumber(token);
                if(number==std::nullopt){
                    fail("invalid radix number literal: "+token);
                }
                //*number是表示optional里面的值，if(number==std::nullopt)分走了optional里面没有值的情况
                return from_number(*number);
            }
            fail("unknown # syntax");
        }
        //读出字符串流stream中下一个完整的列表
        //非法则报错
        //注意：左括号已消耗
        Datum read_list(CharStream& stream){
            //循环以下步骤
            //- 跳过空白、注释，根据首字符分三种情况
            //    - 右括号：收尾
            //    - 点号：进入点对处理
            //        - 若点前无元素，报错退出；否则继续
            //        - 若点后元素个数不为1，报错退出；否则继续
            //        - 若同层括号中出现多个点号，报错退出；否则继续
            //    - 其他：读一个datum加入elements
            //注意：同层括号中至多一个点号，(a . (b . c))成立，(a . b . c)非法
            
            std::vector<Datum> elements;
            while(1){
                //右括号不存在，报错退出
                if(!skip_space_and_comments(stream)){
                    fail("unexpected end of input inside a list");
                }
                const int next=stream.peek();
                //读到右括号，返回列表
                if(next==')'){
                    stream.get();
                    return make_list(elements);
                }
                if(next=='.'){
                    stream.get();
                    if(stream.peek()=='.'){
                        stream.get();
                        //已连续两个点号，只能是‘...’，且后面必须为分隔符，否则报错退出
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
                    //不是‘...’，则必须为一个孤立的点。前后必须都有元素，且后面紧跟分隔符，否则报错退出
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
                    //点后必须恰好有一个datum，读完必须有右括号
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
        //读出字符串流stream中下一个完整的普通原子
        //非法则报错
        Datum read_atom(CharStream& stream,int first){
            //先当作number/rational读取，失败再当作symbol读取，两个都不是就报错退出
            //这样+、-会被当作symbol，而±7/11会被当作数字
            const std::string token=read_token(stream,(char)first);
            const std::optional<std::variant<int,std::pair<int,int>>> number=Lexer::validNumber(token);
            if(number){
                return from_number(*number);
            }
            if(Lexer::validSymbol(token)){
                return Datum(std::make_shared<SymbolDatum>(token));
            }
            fail("invalid token: "+token);
        }
        //读出字符串流stream中下一个完整的quote，name是它的完整名称
        //'x → quote
        //`x → quasiquote
        //,x → quote中求值
        //,@x → quote中求值并展开到外层列表
        Datum read_quote(CharStream& stream,const char* name){
            //不能为空
            if(!skip_space_and_comments(stream)){
                fail(std::string("unexpected end of input after ")+name);
            }
            //返回列表：<内容> <quote完整名>
            return make_list({Datum(std::make_shared<SymbolDatum>(name)),read_datum(stream)});
        }
    }
    //跳过最前的连续空白和行注释并返回true，若到EOF则返回false
    //行注释会吃到换行/EOF为止，换行本身也被吃掉
    bool skip_space_and_comments(CharStream& stream){
        while(1){
            const int character=stream.peek();
            if(character==EOF){
                return false;
            }
            //isspace：判断是否为空格、\n、\t、\r
            if(std::isspace((unsigned char)character)){
                stream.get();
                continue;
            }
            //分号开始行注释，一直吃到换行/EOF
            if(character==';'){
                stream.get();
                while(1){
                    const int comment=stream.get();
                    if(comment==EOF||comment=='\n'){
                        break;
                    }
                }
                continue;
            }
            return true;
        }
    }
    //返回字符串流stream中下一个完整的datum
    Datum read_datum(CharStream& stream){
        //- 跳过空白和注释
        //- 如果EOF，说明没有datum，报错退出；否则继续
        if(!skip_space_and_comments(stream)){
            fail("unexpected end of input");
        }
        const int character=stream.get();
        switch(character){
            case '(':{
                return read_list(stream);
            }
            case ')':{
                fail("unexpected ')'");
            }
            case '\'':{
                return read_quote(stream,"quote");
            }
            case '`':{
                return read_quote(stream,"quasiquote");
            }
            case ',':{
                //区分处理",@"和","
                if(stream.peek()=='@'){
                    stream.get();
                    return read_quote(stream,"unquote-splicing");
                }
                return read_quote(stream,"unquote");
            }
            case '"':{
                return read_string(stream);
            }
            case '#':{
                return read_hash(stream);
            }
            default:{
                return read_atom(stream,character);
            }
        }
    }
}
