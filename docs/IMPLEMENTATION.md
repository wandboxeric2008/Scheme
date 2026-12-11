# Scheme Pro 实现说明

本文档记录本次作业的实现思路、关键决策和验证方式，配合源码阅读。
行为规范以 `OurScheme.md` 为准；本文只解释“怎么做到”。

## 1. 总体数据流

```text
字符流 --Reader--> Datum --Expander--> 展开后的 Datum --Analyzer--> AST --Evaluator--> 值
```

五个阶段各自独立、只通过公开接口交互：

| 阶段 | 接口 | 实现文件 |
|---|---|---|
| Reader | `Reader::read_datum(CharStream&)` | `src/Reader.cpp` |
| Expander | `Expander::expand_top_level` / `register_aliases` | `src/Expander.cpp` |
| Analyzer | `Analyzer::analyze(Datum, CompileEnv&)` | `src/Analyzer.cpp` |
| Evaluator | `Evaluator::evaluate` / `apply` / `make_global_environment` | `src/Evaluator.cpp` |
| 运行时环境 | `Frame::Env` | `src/Frame.cpp` |

`include/DatumUtil.h` 放了一批对 `Datum` 的 inline 工具（构造、拆表、真值判断、结构相等），
三个阶段共用，避免各写一套。

## 2. 构建

`CMakeLists.txt` 定义三个题目要求的目标，外加 OJ 驱动：

- `UTILITY`：`Exception.cpp`、`Frame.cpp`、`Datum.cpp`
- `SCHEME_LIB`：`Reader.cpp`、`Analyzer.cpp`、`Evaluator.cpp`、`Expander.cpp`，`PUBLIC` 链接 `UTILITY`
- `SCHEME_INT`：`src/main.cpp`，交互式解释器
- `code`：`src/oj_main.cpp`，OJ 驱动；输出到仓库根目录，同时复制一份到构建目录

没有显式指定构建类型时默认 `Release`。这一点很关键：CMake 默认不带 `-O`
时解释器会慢一个数量级（100 万次尾调用约 6 秒 vs 0.4 秒）。

## 3. Reader

`CharStream` 只是 `istream` 的薄封装，多记录行号。

`read_datum` 的结构是“先跳过空白/注释，再看首字符分派”：

- `(` → `read_list`；`)` → 报错
- `'`/`` ` ``/`,`/`,@` → 直接构造 `(quote x)` 等表结构
- `"` → 字符串（只认 `\n` `\t` `\\` `\"`，其余转义报错）
- `#` → 布尔、字符、带进制前缀的数
- 其他 → 读一个 token，先试数字，再试符号

几个容易踩的边界：

- **token 分隔符**：除了空白和括号，`'`、`` ` ``、`,` 也必须结束 token，
  否则 `(a'b)` 会把 `a'b` 当成一个符号。
- **点**：只在列表元素边界有意义。读到 `.` 后必须紧跟分隔符，否则是坏 token；
  点前必须有元素、点后必须恰有一个 datum。`...` 是宏的省略号，必须单独识别，
  不能被当成点对分隔符。
- **数字 token 整体判断**：`12abc` 是非法 token，不能切成 `12` 和 `abc`。
- **字符**：只支持 `#\` 加单个字符，`#\space` 这类多字符写法按规范报错。

## 4. 编译期环境与运行时环境

题目把“名字解析”和“值存放”拆成了两层，实现上必须严格对齐：

- `Frame::CompileEnv` 在分析期给每个名字分配 `(depth, index)`：
  depth 是跨越几层环境，index 是本层第几个槽位。
- `Frame::Env` 在运行期是“一组槽位 + 指向外层环境的 `shared_ptr`”。
  前 4 个槽位直接内嵌在对象里，多出来的才放进 `vector`，这样普通的两三个
  参数的调用帧不需要额外的堆分配。`get/set` 先按 depth 向外走，再按 index
  取值，内嵌段和 `vector` 段用同一个下标顺序，所以调用方看不出区别。

两者一致的前提是**添加顺序一致**：`lambda` 分析时按参数顺序调用
`CompileEnv::add`，调用时 `ClosureProcedure::apply` 也按同样顺序 `Env::add`。
全局环境先由 `make_global_environment` 安装原语，之后每个顶层 `define`
在两边同时追加，于是槽位天然对齐。

`CompileEnv` 里还有 `introduced_aliases`：宏展开产生的内部名字通过它映射回
定义处的原始名字，这是卫生性机制的一半（见第 7 节）。

## 5. Analyzer

AST 节点定义在 `src/Analyzer.cpp` 的匿名命名空间里，共有：
字面量、变量引用、`if`、`begin`、`define`、`set!`、`lambda`、调用。

分析规则：

- 符号 → `CompileEnv::resolve` 得到词法地址；解析不到立即报错（未绑定变量）。
- `quote` 整体作为字面量，不分析内部结构。
- `define`：
  1. 必须在全局环境（`is_global()`）中，否则报错；
  2. 检查重名；
  3. **先 `add(name)` 预留槽位**，再分析初始化表达式 —— 这样
     `(define (f n) (f (- n 1)))` 的函数体里能解析到 `f`；
  4. 初始化分析失败时 `remove_last()` 回滚，保证后续顶层定义的槽位不乱。
  `(define (f x) body ...)` 先改写成 `(define f (lambda (x) body ...))`。
- `lambda`：参数表支持固定参数、`(x . rest)`、纯 `args`；重复参数报错。
  参数加入新的子 `CompileEnv`，函数体在子环境中分析。
- 调用：先分析 operator（可以是任意表达式，如 `((if #t + -) 3 4)`），
  再逐个分析操作数。

## 6. Evaluator

### 6.1 数值

整数和有理数统一成 `Fraction{numerator, denominator}`（`long long`），
每次运算用 `__int128` 做中间量、约分、检查是否超出 `int` 范围，最后再转回
`Datum`（分母为 1 就转成整数）。除零、结果溢出都显式抛异常。

### 6.2 过程与闭包

- `PrimitiveProcedure` 包一个 `std::function`，参数个数和类型在 lambda 里检查。
- `ClosureProcedure::apply` 建立新帧、绑定参数（含 rest 列表），
  按顺序求值 body，最后一个表达式处于尾位置。
- `lambda` 求值时用 `environment.shared_from_this()` 捕获定义处环境。

### 6.3 尾调用（Bonus A）

`ASTNodeBase::eval` 返回 `EvalResult`，它要么是值，要么是 `TailCall`
（过程 + 实参 + 环境）。规则：

- 处于尾位置的 `if` 分支、`begin` 最后一项、过程体最后一项、调用，
  都把 `TailCall` 直接向上返回；
- `Evaluator::evaluate` / `apply` 是蹦床（trampoline）：拿到 `TailCall` 就
  就地重新分派，不再压 C++ 栈。

因此自递归、互递归（含 `letrec` 生成的互递归）在尾位置都不增长调用栈。
`tests/tail.in` 覆盖了 100 万次自递归、100 万次带副作用的递归、
`letrec` 互递归和宏展开后的尾递归。

## 7. Expander

### 7.1 派生形式

每个派生形式都展开成核心语法，然后继续展开结果，直到头部不再是派生形式：

| 形式 | 展开 |
|---|---|
| `let` | `((lambda (x ...) body ...) init ...)` |
| `letrec` | `(let ((x #f) ...) (set! x init) ... body ...)` |
| `cond` | 按规范逐条展开成 `if`，test-only 与 `=>` 用临时绑定保证只求值一次 |
| `and` / `or` | 展开成 `if` / `let`+`if`，保持短路和“返回原值” |

`cond` 的临时变量和 `or` 的临时变量都由 `fresh_name` 生成唯一名字
（形如 `tmp#12`），不会捕获用户变量。

### 7.2 syntax-rules

- 匹配：模式变量逐个绑定；同一变量重复出现时用结构相等校验；
  字面量（literal 列表 + 宏名本身）按名字匹配；`_` 通配。
- 省略号：`(p ... rest)` 用“先贪心、失败回溯”的方式决定重复次数；
  零次重复也会为子模式里的变量建立空的序列绑定，否则
  `(make-list)` 这种零参数用法会让模板算不出长度。
- 模板：模式变量按当前省略号下标取值；`(x ...)` 按绑定长度拼接；
  嵌套省略号（`((a b) ...)`）按深度逐层展开。
- 卫生性：模板里**不是**模式变量、也不是语法关键字/已定义宏的名字，
  会被改写成唯一内部名（`tmp#7`），并把 `内部名 -> 原名` 登记进
  `CompileEnv` 的 alias 表。这样调用处的同名局部变量不会影响宏内部绑定，
  宏内部引用的全局过程仍能通过 alias 解析到。

`define-syntax` 只允许出现在顶层第一个普通表达式之前；之后再出现会报错。

## 8. 测试

`tests/` 下是自建用例，每个 `NAME.in` 第一行是 OJ 模式，`NAME.exp` 是期望输出：

```sh
cmake -S . -B build && cmake --build build
bash tests/run.sh
```

覆盖范围：

- `reader_ok/2/3`、`reader_err1..5`：字面量、点对、注释、字符串转义、字符、
  进制与有理数、各种非法输入
- `analyzer`、`analyzer2`：核心形式、未绑定变量、重复定义、重复参数、局部 define
- `evaluator`、`eval2`：数值、列表、谓词、闭包与状态、arity 错误、`eq?`/`equal?` 区别
- `integration`、`integration2`：`let`/`letrec`/`cond`/`and`/`or` 的语义细节
- `macro`、`macro2`：省略号（零次/多次/嵌套）、点对模式、字面量、递归宏、
  嵌套宏、卫生性
- `errors`：出错后能否继续处理后续输入
- `tail`：尾调用不爆栈

另外用 `-fsanitize=address,undefined` 全量跑过一遍，无越界、无未定义行为。

## 9. 已知限制

- 没有垃圾回收（未做 Bonus B）：闭包与其环境互相引用时会形成 `shared_ptr`
  环，进程退出前不释放。功能上不影响，`valgrind` 会报 still reachable。
- 宏的 literal 匹配按符号名比较，不是完整的词法绑定身份比较，与 R5RS
  完整 hygienic macro 仍有差距（规范 5.5 节已说明）。
- 非尾递归的深层递归仍受 C++ 栈限制。
- `display`、向量、完整数值塔不在本作业范围内。

## 10. 性能优化

优化前用 callgrind 看过：**24% 的指令花在 malloc/free 上**，其次是 `evaluate` 的分派和 `normalize` 里的 128 位除法。
所以重点不是改算法，而是砍分配。

基准（Release，同一台机器上新旧版本交替各跑 5 轮取最小值）：

| 基准 | 内容 | 优化前 | 优化后 | 加速 |
|---|---|---|---|---|
| bench1 | 100 万次尾递归 | 406 ms | 234 ms | 1.74× |
| bench2 | `(fib 25)` | 151 ms | 72 ms | 2.10× |
| bench3 | 100 万次带 `set!` 的循环 | 640 ms | 342 ms | 1.87× |
| bench4 | 20 万次遍历 5 元素表 | 903 ms | 435 ms | 2.08× |

做了六件事：

1. **值对象缓存**：布尔值只有两个、Void 只有一个，整个程序共用；`-16..1024` 的整数也预先建好。
   这些值不可变，共享不影响 `eq?`/`equal?` 的语义。
2. **一次分配**：`Datum(new X(...))` 会分配对象和控制块两次内存，改成 `std::make_shared<X>(...)` 只分配一次。
3. **`as<T>()`**：取子类指针时直接转原始指针，不再复制 `shared_ptr`，省掉引用计数的加减。
4. **实参视图**：`Arguments` 只指向调用者准备好的数组；调用点在实参不超过 4 个时用栈数组，不分配 `vector`。
5. **调用帧内嵌**：`Env` 前 4 个槽位直接放在对象里，超过才分配 `vector`，普通调用因此少一次堆分配。
6. **整数快路径**：加减乘除和比较先判断两边是不是整数，是就直接算，跳过约分里的 `gcd` 和 128 位除法。

另外在 CMake 里开了 LTO，让 `evaluate`/`invoke`/`apply` 能跨文件内联（先 `check_ipo_supported`，不支持就自动跳过）。

试过又撤掉的：把尾调用实参内嵌进 `TailCall`。结构变大后 `EvalResult` 每次返回都要多拷一百多字节，
实测反而慢了约 10%，所以退回 `vector`。

优化只动了数据怎么放、怎么传，求值语义没有变化：`tests/run.sh` 仍然 18/18 通过，
100 万次尾递归在 1 MiB 栈下照常跑完。