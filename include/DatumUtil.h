#ifndef SCHEME_PRO_DATUM_UTIL_H
#define SCHEME_PRO_DATUM_UTIL_H

#include"Datum.h"
#include<string>
#include<utility>
#include<vector>

//各种工具函数汇集于此
namespace Datum_Utility{
    //返回指向value对应的具体类型的封装的原始指针
    //调用前必须先检查T是否与value类型一致
    template<typename T>
    inline const T* as(const Datum& value){
        return (const T*)(value.base.get());
    }
    //true→#t
    //false→#f
    inline Datum make_boolean(bool value){
        //全场唯一#t和#f，static静态周期
        static const Datum the_true(std::make_shared<BooleanDatum>(true));
        static const Datum the_false(std::make_shared<BooleanDatum>(false));
        //和全场唯一Nil做区分
        //the_nil是sharedptr的指向对象，静态周期，程序结束后销毁，同时sharedptr计数归零默认delete，于
        //是二次释放造成错误，因此需要删除器；而the_true/false是本身就是sharedptr，静态周期，程序结束自
        //动销毁的同时默认delete，没问题，因此不需要删除器
        return value?the_true:the_false;
    }
    //返回integer的封装
    inline Datum make_integer(int value){
        //第一次调用时，给常用的整数创建唯一sharedptr，以节省空间和效率
        static const int lowest=-16;
        static const int highest=1024;
        static const std::vector<Datum> cache=[]{
            std::vector<Datum> values;
            //提前申请空间，避免反复扩容
            values.reserve((size_t)(highest-lowest+1));
            for(int current=lowest;current<=highest;++current){
                values.push_back(Datum(std::make_shared<IntegerDatum>(current)));
            }
            return values;
        }();
        //常用的整数用全场唯一sharedptr，其余整数随时创建sharedptr
        if(value>=lowest&&value<=highest){
            return cache[(size_t)(value-lowest)];
        }
        return Datum(std::make_shared<IntegerDatum>(value));
    }
    //返回character的封装
    inline Datum make_character(char value){
        return Datum(std::make_shared<CharacterDatum>(value));
    }
    //返回string的封装
    inline Datum make_string(std::string value){
        return Datum(std::make_shared<StringDatum>(std::move(value)));
    }
    //返回symbol的封装
    inline Datum make_symbol(std::string value){
        return Datum(std::make_shared<SymbolDatum>(std::move(value)));
    }
    //返回全场唯一真void
    inline Datum make_void(){
        //同#t、#f
        static const Datum the_void(std::make_shared<VoidDatum>());
        return the_void;
    }
    //返回nil
    inline Datum make_nil(){
        return NilAccessor::nil_datum();
    }
    //返回pair<first,second>的封装
    inline Datum make_pair(const Datum& first,const Datum& second){
        return Datum(std::make_shared<PairDatum>(std::make_pair(first,second)));
    }
    //判断是否为nil
    inline bool is_nil(const Datum& value){
        return value.getType()==Datum_Type::D_NIL;
    }
    //判断是否为pair<Datum,Datum>
    inline bool is_pair(const Datum& value){
        return value.getType()==Datum_Type::D_Pair;
    }
    //判断是否为symbol
    inline bool is_symbol(const Datum& value){
        return value.getType()==Datum_Type::D_Symbol;
    }
    //返回symbol-token内容
    //调用前必须保证其类型为symbol
    inline const std::string& symbol_text(const Datum& value){
        return as<SymbolDatum>(value)->value;
    }
    //返回pair.first
    inline Datum car_of(const Datum& value){
        return as<PairDatum>(value)->value.first;
    }
    //返回pair.second
    inline Datum cdr_of(const Datum& value){
        return as<PairDatum>(value)->value.second;
    }
    //将items拼成proper-list并返回
    inline Datum make_list(const std::vector<Datum>& items){
        Datum result=make_nil();
        for(auto it=items.rbegin();it!=items.rend();++it){
            result=make_pair(*it,result);
        }
        return result;
    }
    //用一组元素拼成列表，最后加一个元素tail
    inline Datum make_list_with_tail(const std::vector<Datum>& items,const Datum& tail){
        Datum result=tail;
        for(auto it=items.rbegin();it!=items.rend();++it){
            result=make_pair(*it,result);
        }
        return result;
    }
    //把list-value拆成vector赋给out，只有遇到循环结构时out里的内容不不能用
    //若为proper-list则返回true，非proper返回false
    inline bool list_to_vector(const Datum& value,std::vector<Datum>& out){
        Datum current=value;
        while(is_pair(current)){
            out.push_back(car_of(current));
            current=cdr_of(current);
        }
        return is_nil(current);
    }
    //判断value的bool，只有#f才是false
    inline bool is_true(const Datum& value){
        if(value.getType()!=Datum_Type::D_Boolean){
            return true;
        }
        return as<BooleanDatum>(value)->value;
    }
    //判断value是否为数字（integer/rational）
    inline bool is_number(const Datum& value){
        return value.getType()==Datum_Type::D_Integer||value.getType()==Datum_Type::D_Rational;
    }
    //把(integer/rational)value的分子赋给numerator，分母赋给denomination，并返回true
    //若value类型错误则直接返回false
    //有理数统一把负号放在分子上
    inline bool number_to_fraction(const Datum& value,long long& numerator,long long& denominator){
        if(value.getType()==Datum_Type::D_Integer){
            numerator=as<IntegerDatum>(value)->value;
            denominator=1;
            return true;
        }
        if(value.getType()==Datum_Type::D_Rational){
            const std::pair<int,int> fraction=as<RationalNumberDatum>(value)->value;
            numerator=fraction.first;
            denominator=fraction.second;
            if(denominator<0){
                numerator=-numerator;
                denominator=-denominator;
            }
            return true;
        }
        return false;
    }
    //判断两个数a、b是否相等
    //若a或b类型错误则返回false
    inline bool number_equal(const Datum& a,const Datum& b){
        long long an=0,ad=1,bn=0,bd=1;
        if(!number_to_fraction(a,an,ad)||!number_to_fraction(b,bn,bd)){
            return false;
        }
        return an*bd==bn*ad;
    }
    //判断两个token a、b是否完全相等，包括结构、类型、内容
    inline bool datum_equal(const Datum& a,const Datum& b){
        //同一个token的封装，相等
        if(a.base.get()==b.base.get()){
            return true;
        }
        //类型均为数，比较内容(数值)
        if(is_number(a)&&is_number(b)){
            return number_equal(a,b);
        }
        //类型不同则不同
        if(a.getType()!=b.getType()){
            return false;
        }
        //类型相同看内容
        switch(a.getType()){
            case Datum_Type::D_Boolean:{
                return as<BooleanDatum>(a)->value==as<BooleanDatum>(b)->value;
            }
            case Datum_Type::D_Character:{
                return as<CharacterDatum>(a)->value==as<CharacterDatum>(b)->value;
            }
            case Datum_Type::D_String:{
                return as<StringDatum>(a)->value==as<StringDatum>(b)->value;
            }
            case Datum_Type::D_Symbol:{
                return as<SymbolDatum>(a)->value==as<SymbolDatum>(b)->value;
            }
            //pair则递归比较
            case Datum_Type::D_Pair:{
                return datum_equal(car_of(a),car_of(b))&&datum_equal(cdr_of(a),cdr_of(b));
            }
            case Datum_Type::D_NIL:{
                return true;
            }
            default:{
                return false;
            }
        }
    }
}
#endif