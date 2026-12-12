#include "Exception.h"

namespace SchemeException{
    //接收reader问题并报错
    Reader_Error::Reader_Error(const std::string& msg,std::optional<Position> pos):std::
        runtime_error(msg),position(pos){}
    //接收致命问题并报错
    Fatal_Error::Fatal_Error(const std::string& msg,std::optional<Position> pos):std::
        runtime_error(msg),position(pos){}
    //接收死循环问题并报错
    Infinite_Loop::Infinite_Loop(const std::string& msg,std::optional<Position> pos):std::
        runtime_error(msg), position(pos){}
    //接收analyzer问题并报错
    Analyzer_Error::Analyzer_Error(const std::string& msg,std::optional<Position> pos):std::
        runtime_error(msg), position(pos){}
}
