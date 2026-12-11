#include"Datum.h"

namespace Datum_Utility{
    //用于给子类覆写，基类调用则报错
    void DatumBase::write(std::ostream&) const{
        throw std::logic_error("Writing is not supported for this datum type");
        return;
    }
    //Datum的构造函数，将成员base初始化为datum
    Datum::Datum(DatumBase* datum):base(datum){}
    //Datum的构造函数，将成员base移动赋值为datum
    Datum::Datum(std::shared_ptr<DatumBase> datum):base(std::move(datum)){}
    //返回指向本封装的指针
    Datum* Datum::operator->(){
        return this;
    }
    //返回本封装的引用
    Datum& Datum::operator*(){
        return *this;
    }
    //返回指向本封装的指针
    Datum* Datum::get(){
        return this;
    }
    //返回本封装对应token的类型
    Datum_Type Datum::getType() const{
        return base->getType();
    }

    //using BooleanDatum=DatumTemplate<bool,Datum_Type::D_Boolean>;
    //这里BooleanDatum并非普通类，而是模板特化类的显示特化，因此其成员函数前需加template<>
    //其余同理

    //根据out输出token内容
    template<>
    void BooleanDatum::write(std::ostream& out) const{
        out<<(value?"#t":"#f");
        return;
    }
    //根据out输出：#\\<token内容>
    template<>
    void CharacterDatum::write(std::ostream& out) const{
        out<<"#\\"<<value;
        return;
    }
    //根据out输出：<"><token内容><">
    template<>
    void StringDatum::write(std::ostream& out) const{
        out<<"\""<<value<<"\"";
        return;
    }
    //根据out输出token内容
    template<>
    void SymbolDatum::write(std::ostream& out) const{
        out<<value;
        return;
    }
    //根据out输出token内容
    template<>
    void IntegerDatum::write(std::ostream& out) const{
        out<<value;
        return;
    }
    //根据out输出：<分子>/<分母>
    template<>
    void RationalNumberDatum::write(std::ostream& out) const{
        out<<value.first<<"/"<<value.second;
        return;
    }
    //根据out输出：(<a_1> <a_2> ... <a_n-1> . <a_n>)
    template<>
    void PairDatum::write(std::ostream& out) const{
        out<<"(";
        Datum current=Datum(new PairDatum(value));
        //pair也可看作列表
        //对于列表pair<a1,pair<a2,pair<...pair<an,()>>>>>，往里递归，一层层拨开并输出，直到其不再是
        //pair为止，此时跳出循环
        while(current.base->getType()==Datum_Type::D_Pair){
            //while条件确认其类型仍为pair后，将current.base从sharedptr<DatumBase>类型转换为
            //charedptr<PairDatum>类型
            auto listDatum=std::static_pointer_cast<PairDatum>(current.base);
            listDatum->value.first.base->write(out);
            current=listDatum->value.second;
            if(current.base->getType()==Datum_Type::D_Pair){
                out<<" ";
            }
        }
        if(current.base->getType()!=Datum_Type::D_NIL){
            out<<" . ";
            current.base->write(out);
        }
        out<<")";
    }
    //根据out输出：#<void>
    //<、>为输出内容
    void VoidDatum::write(std::ostream& out) const{
        out<<"#<void>";
        return;
    }
    //根据out输出：()
    void NilDatum::write(std::ostream& out) const{
        out<<"()";
        return;
    }
}
