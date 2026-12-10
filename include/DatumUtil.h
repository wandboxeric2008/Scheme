#ifndef SCHEME_PRO_DATUM_UTIL_H
#define SCHEME_PRO_DATUM_UTIL_H

#include"Datum.h"

#include<string>
#include<utility>
#include<vector>

//Datum 的构造与拆表工具
//Reader 造字面量、Analyzer 查表形状、Evaluator 拼返回值、Expander 比对语法，都要用到这些函数；
//集中放在这里，避免四个模块各写一套，出问题时也只需要改一处
namespace Datum_Utility{
    //构造布尔值
    inline Datum make_boolean(bool value){
        return (Datum(new BooleanDatum(value)));
    }

    //构造整数
    inline Datum make_integer(int value){
        return (Datum(new IntegerDatum(value)));
    }

    //构造字符
    inline Datum make_character(char value){
        return (Datum(new CharacterDatum(value)));
    }

    //构造字符串
    inline Datum make_string(std::string value){
        return (Datum(new StringDatum(std::move(value))));
    }

    //构造符号
    inline Datum make_symbol(std::string value){
        return (Datum(new SymbolDatum(std::move(value))));
    }

    //构造 Void
    //define、set!、write 这类表达式求值后返回它，交互循环见它就什么都不打印
    inline Datum make_void(){
        return (Datum(new VoidDatum()));
    }

    //空表
    //NilDatum 是单例，整个程序共用同一个对象，eq? 和 equal? 都靠这一点
    inline Datum make_nil(){
        return (NilAccessor::nil_datum());
    }

    //构造一个 Pair
    inline Datum make_pair(const Datum& first,const Datum& second){
        return (Datum(new PairDatum(std::make_pair(first,second))));
    }

    //判断是不是空表
    inline bool is_nil(const Datum& value){
        return (value.getType()==Datum_Type::D_NIL);
    }

    //判断是不是 Pair
    inline bool is_pair(const Datum& value){
        return (value.getType()==Datum_Type::D_Pair);
    }

    //判断是不是符号
    inline bool is_symbol(const Datum& value){
        return (value.getType()==Datum_Type::D_Symbol);
    }

    //取符号名
    //调用前必须确认它确实是符号，否则 static_pointer_cast 会拿到空指针
    inline const std::string& symbol_text(const Datum& value){
        return (std::static_pointer_cast<SymbolDatum>(value.base)->value);
    }

    //取 Pair 的 car
    inline Datum car_of(const Datum& value){
        return (std::static_pointer_cast<PairDatum>(value.base)->value.first);
    }

    //取 Pair 的 cdr
    inline Datum cdr_of(const Datum& value){
        return (std::static_pointer_cast<PairDatum>(value.base)->value.second);
    }

    //用一组元素拼成 proper list，尾部是空表
    inline Datum make_list(const std::vector<Datum>& items){
        Datum result=make_nil();
        for(auto it=items.rbegin();it!=items.rend();++it){
            result=make_pair(*it,result);
        }
        return (result);
    }

    //用一组元素拼成列表，尾部由调用者指定
    //点对 (a b . c) 就是这么拼出来的
    inline Datum make_list_with_tail(const std::vector<Datum>& items,const Datum& tail){
        Datum result=tail;
        for(auto it=items.rbegin();it!=items.rend();++it){
            result=make_pair(*it,result);
        }
        return (result);
    }

    //把 proper list 拆成 vector，成功返回 true
    //遇到点对或循环结构返回 false，此时 out 里的内容不能用
    inline bool list_to_vector(const Datum& value,std::vector<Datum>& out){
        Datum current=value;
        while(is_pair(current)){
            out.push_back(car_of(current));
            current=cdr_of(current);
        }
        return (is_nil(current));
    }

    //Scheme 的真值判断：只有 #f 是假，0、空表、空字符串都是真
    inline bool is_true(const Datum& value){
        if(value.getType()!=Datum_Type::D_Boolean){
            return (true);
        }
        return (std::static_pointer_cast<BooleanDatum>(value.base)->value);
    }

    //判断是不是数字（整数或有理数）
    inline bool is_number(const Datum& value){
        return (value.getType()==Datum_Type::D_Integer||value.getType()==Datum_Type::D_Rational);
    }

    //把整数或有理数拆成分子/分母
    //有理数统一把负号放在分子上，后面的比较和运算就不用再分情况
    inline bool number_to_fraction(const Datum& value,long long& numerator,long long& denominator){
        if(value.getType()==Datum_Type::D_Integer){
            numerator=std::static_pointer_cast<IntegerDatum>(value.base)->value;
            denominator=1;
            return (true);
        }
        if(value.getType()==Datum_Type::D_Rational){
            const std::pair<int,int> fraction=std::static_pointer_cast<RationalNumberDatum>(value.base)->value;
            numerator=fraction.first;
            denominator=fraction.second;
            if(denominator<0){
                numerator=-numerator;
                denominator=-denominator;
            }
            return (true);
        }
        return (false);
    }

    //按数值比较两个数，2 和 2/1 算相等
    inline bool number_equal(const Datum& a,const Datum& b){
        long long an=0,ad=1,bn=0,bd=1;
        if(!number_to_fraction(a,an,ad)||!number_to_fraction(b,bn,bd)){
            return (false);
        }
        return (an*bd==bn*ad);
    }

    //结构相等，equal? 和宏的模式匹配都用它
    //数字按值比、字符串按内容比、Pair 递归比，过程只能按身份比
    inline bool datum_equal(const Datum& a,const Datum& b){
        if(a.base.get()==b.base.get()){
            return (true);
        }
        if(is_number(a)&&is_number(b)){
            return (number_equal(a,b));
        }
        if(a.getType()!=b.getType()){
            return (false);
        }
        switch(a.getType()){
            case Datum_Type::D_Boolean:{
                return (std::static_pointer_cast<BooleanDatum>(a.base)->value==
                        std::static_pointer_cast<BooleanDatum>(b.base)->value);
            }
            case Datum_Type::D_Character:{
                return (std::static_pointer_cast<CharacterDatum>(a.base)->value==
                        std::static_pointer_cast<CharacterDatum>(b.base)->value);
            }
            case Datum_Type::D_String:{
                return (std::static_pointer_cast<StringDatum>(a.base)->value==
                        std::static_pointer_cast<StringDatum>(b.base)->value);
            }
            case Datum_Type::D_Symbol:{
                return (std::static_pointer_cast<SymbolDatum>(a.base)->value==
                        std::static_pointer_cast<SymbolDatum>(b.base)->value);
            }
            case Datum_Type::D_Pair:{
                return (datum_equal(car_of(a),car_of(b))&&datum_equal(cdr_of(a),cdr_of(b)));
            }
            case Datum_Type::D_NIL:{
                return (true);
            }
            default:{
                return (false);
            }
        }
    }
}

#endif //SCHEME_PRO_DATUM_UTIL_H
