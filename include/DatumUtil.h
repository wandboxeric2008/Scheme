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
    //把Datum当成指定子类来用，直接取原始指针
    //shared_ptr本身不能为空，调用期间datum一直活着，所以不需要再复制一份去管生命周期；
    //比static_pointer_cast少一次引用计数的加减，热路径上差别很明显
    template<typename T>
    inline const T* as(const Datum& value){
        return (static_cast<const T*>(value.base.get()));
    }

    //布尔值只有true和false两种，整个程序共用同一对对象
    //每次比较、每个谓词都要返回#t/#f，缓存以后就不用每次都分配一个新的Datum
    //布尔值是不可变的，共享不会影响eq?/equal?的语义
    inline Datum make_boolean(bool value){
        static const Datum the_true(std::make_shared<BooleanDatum>(true));
        static const Datum the_false(std::make_shared<BooleanDatum>(false));
        return (value?the_true:the_false);
    }

    //常用的整数也缓存
    //解释器里循环变量、下标、小结果大多落在这个范围，
    //缓存以后这些运算就不用再分配对象；整数同样不可变，共享是安全的
    inline Datum make_integer(int value){
        static const int lowest=-16;
        static const int highest=1024;
        static const std::vector<Datum> cache=[]{
            std::vector<Datum> values;
            values.reserve((size_t)(highest-lowest+1));
            for(int current=lowest;current<=highest;++current){
                values.push_back(Datum(std::make_shared<IntegerDatum>(current)));
            }
            return (values);
        }();
        if(value>=lowest&&value<=highest){
            return (cache[(size_t)(value-lowest)]);
        }
        return (Datum(std::make_shared<IntegerDatum>(value)));
    }

    //构造字符
    inline Datum make_character(char value){
        return (Datum(std::make_shared<CharacterDatum>(value)));
    }

    //构造字符串
    inline Datum make_string(std::string value){
        return (Datum(std::make_shared<StringDatum>(std::move(value))));
    }

    //构造符号
    inline Datum make_symbol(std::string value){
        return (Datum(std::make_shared<SymbolDatum>(std::move(value))));
    }

    //构造Void
    //只有一种Void，缓存起来共用
    //define、set!、write 这类表达式求值后返回它，交互循环见它就什么都不打印
    inline Datum make_void(){
        static const Datum the_void(std::make_shared<VoidDatum>());
        return (the_void);
    }

    //空表
    //NilDatum 是单例，整个程序共用同一个对象，eq? 和 equal? 都靠这一点
    inline Datum make_nil(){
        return (NilAccessor::nil_datum());
    }

    //构造一个Pair
    inline Datum make_pair(const Datum& first,const Datum& second){
        return (Datum(std::make_shared<PairDatum>(std::make_pair(first,second))));
    }

    //判断是不是空表
    inline bool is_nil(const Datum& value){
        return (value.getType()==Datum_Type::D_NIL);
    }

    //判断是不是Pair
    inline bool is_pair(const Datum& value){
        return (value.getType()==Datum_Type::D_Pair);
    }

    //判断是不是符号
    inline bool is_symbol(const Datum& value){
        return (value.getType()==Datum_Type::D_Symbol);
    }

    //取符号名
    //调用前必须确认它确实是符号，否则取到的指针是错的
    inline const std::string& symbol_text(const Datum& value){
        return (as<SymbolDatum>(value)->value);
    }

    //取Pair的car
    inline Datum car_of(const Datum& value){
        return (as<PairDatum>(value)->value.first);
    }

    //取Pair的cdr
    inline Datum cdr_of(const Datum& value){
        return (as<PairDatum>(value)->value.second);
    }

    //用一组元素拼成proper list，尾部是空表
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

    //把proper list拆成vector，成功返回true
    //遇到点对或循环结构返回false，此时out里的内容不能用
    inline bool list_to_vector(const Datum& value,std::vector<Datum>& out){
        Datum current=value;
        while(is_pair(current)){
            out.push_back(car_of(current));
            current=cdr_of(current);
        }
        return (is_nil(current));
    }

    //Scheme的真值判断：只有#f是假，0、空表、空字符串都是真
    inline bool is_true(const Datum& value){
        if(value.getType()!=Datum_Type::D_Boolean){
            return (true);
        }
        return (as<BooleanDatum>(value)->value);
    }

    //判断是不是数字（整数或有理数）
    inline bool is_number(const Datum& value){
        return (value.getType()==Datum_Type::D_Integer||value.getType()==Datum_Type::D_Rational);
    }

    //把整数或有理数拆成分子/分母
    //有理数统一把负号放在分子上，后面的比较和运算就不用再分情况
    inline bool number_to_fraction(const Datum& value,long long& numerator,long long& denominator){
        if(value.getType()==Datum_Type::D_Integer){
            numerator=as<IntegerDatum>(value)->value;
            denominator=1;
            return (true);
        }
        if(value.getType()==Datum_Type::D_Rational){
            const std::pair<int,int> fraction=as<RationalNumberDatum>(value)->value;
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
    //数字按值比、字符串按内容比、Pair递归比，过程只能按身份比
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
                return (as<BooleanDatum>(a)->value==as<BooleanDatum>(b)->value);
            }
            case Datum_Type::D_Character:{
                return (as<CharacterDatum>(a)->value==as<CharacterDatum>(b)->value);
            }
            case Datum_Type::D_String:{
                return (as<StringDatum>(a)->value==as<StringDatum>(b)->value);
            }
            case Datum_Type::D_Symbol:{
                return (as<SymbolDatum>(a)->value==as<SymbolDatum>(b)->value);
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
