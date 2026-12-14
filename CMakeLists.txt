#检查cmake版本，<4.1.2则终止项目配置
cmake_minimum_required(VERSION 4.1.2)

#创建名为Scheme_Pro的cmake项目，指定项目中使用的编程语言为c++
project(Scheme_Pro LANGUAGES CXX)

#默认用Release构建
#不指定构建类型时CMake会退化成-O0，解释器会慢一个数量级（100万次尾调用要6秒，Release下0.4秒）
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

#开启链接时优化
#evaluate、invoke、apply这些函数被各个AST节点频繁调用，
#跨文件内联以后可以省掉函数调用的开销，也让编译器有机会把热路径排得更紧凑
include(CheckIPOSupported)
check_ipo_supported(RESULT SCHEME_IPO_SUPPORTED OUTPUT SCHEME_IPO_MESSAGE)
if(SCHEME_IPO_SUPPORTED)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
endif()

#将c++的语言标准设置为c++23
set(CMAKE_CXX_STANDARD 23)

#要求编译器必须满足刚刚指定的c++语言标准，不能退化
set(CMAKE_CXX_STANDARD_REQUIRED ON)

#关闭编译器的语言拓展，使用标准c++模式
set(CMAKE_CXX_EXTENSIONS OFF)

#创建名为UTILITY的库
#基础工具库，为解释器提供基础数据结构、异常、环境相关功能
add_library(UTILITY
    src/Exception.cpp
    src/Frame.cpp
    src/Datum.cpp
)

#创建名为SCHEME_LIB的库
#核心库，负责解释器的读取、分析、求值、语法展开
add_library(SCHEME_LIB
    src/Reader.cpp
    src/Analyzer.cpp
    src/Evaluator.cpp
    src/Expander.cpp
)

#创建名为SCHEME_INT的可执行目录
#可执行程序，解释器的程序入口
add_executable(SCHEME_INT
    src/main.cpp
)

#设置头文件搜索路径
#格式：<库名> PUBLIC/PRIVATE/INTERFACE <路径>
#含义：PUBLIC:本库及其依赖者均能直接访问本路径
#      PRIVATE:仅本库能直接访问本路径
#      INTERFACE:仅本库的依赖者能直接访问本路径
target_include_directories(UTILITY PUBLIC include)
target_include_directories(SCHEME_LIB PUBLIC include)
target_include_directories(SCHEME_INT PRIVATE include)

#设置库依赖关系
#格式：<库名1> PUBLIC/PRIVATE <库名2>
#含义：PUBLIC:库1依赖库2，库1的依赖者继承对库2的依赖关系
#      PRIVATE:仅库1依赖库2
#      INTERFACE:仅库1的依赖者依赖库2
target_link_libraries(SCHEME_LIB PUBLIC UTILITY)
target_link_libraries(SCHEME_INT PRIVATE SCHEME_LIB)

#OJ驱动
#输入首行选模式（READER/ANALYZER/EVALUATOR/INTEGRATION），后面是Scheme datum，结果直接写标准输出
#可执行文件名必须是code，并生成在仓库根目录，评测脚本会在根目录下找它
add_executable(code
    src/oj_main.cpp
)
target_include_directories(code PRIVATE include)
target_link_libraries(code PRIVATE SCHEME_LIB)
set_target_properties(code PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}")
#构建目录里再放一份，方便直接 ./build/code 调试
add_custom_command(TARGET code POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:code>" "${CMAKE_BINARY_DIR}/code"
)
