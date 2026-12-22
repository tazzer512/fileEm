#pragma once
// What core/java_code makes of a method's bytecode and core/java_decompiler prints: expressions, statements, variables.
// Internal to the decompiler.

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/java_class.h"

namespace fileem::java {

/// This method can't be written as Java (it is shown as bytecode instead).
struct Unsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};
/// The decompiler was asked to stop.
struct Stopped {};

struct Expr;
struct Var;
struct Stmt;
using E = std::shared_ptr<Expr>;
using V = std::shared_ptr<Var>;
using List = std::vector<Stmt>;

enum class X : std::uint8_t {
    Number, String, Null, ClassLiteral, This, Local, Field, Index, Length, Call, New, NewArray, Unary, Binary, Ternary,
    Cast, InstanceOf, Assign, Increment, Lambda, MethodRef, Concat, Compare
};

struct Expr {
    X kind = X::Null;
    std::string type;                // descriptor of the value; empty for null
    std::string owner, name, desc;   // members; a cast's, instanceof's or class literal's type is in `desc`
    std::string op;                  // operators ("+", "&&", "!"); an assignment's ("", "+")
    std::vector<E> a;                // operands. Call: receiver first unless `flag` (static), then the arguments
    std::int64_t number = 0;
    double real = 0;
    V var;
    bool flag = false;               // Call, Field: static. New: constructed. Increment: prefix. Compare: NaN is 1
    bool special = false;            // Call: invokespecial
    int pc = -1;                     // where it was made
    int depth = 1;
    std::size_t size = 1;  // expressions in it, those in several places counted for each
    bool held = false;     // part of another expression
    // Lambda
    std::vector<V> params;
    std::shared_ptr<List> body;
};

struct Var {
    int slot = -1;
    std::string name;        // from the debug table, or chosen when printed
    std::string type;        // descriptor
    std::string signature;   // generic type, when known
    bool synthetic = true;   // no name in the class file
    bool bool_use = false;   // used where a boolean is wanted
    bool parameter = false;
    std::vector<E> stores;
    E alias;                 // a lambda's captured value: printed instead
    bool named = false;
};

enum class S : std::uint8_t { Expr, Return, Throw, If, Loop, Block, Jump, Switch, Try, Lock, Assert };
enum class Loop : std::uint8_t { Forever, While, DoWhile, For, ForEach };
enum class TryKind : std::uint8_t { Plain, Lock, Resource };

struct Case {
    std::vector<std::int64_t> values;
    std::vector<std::string> labels;  // printed instead of the values: strings and enum constants
    bool is_default = false;
    int target = -1;
    List body;
    bool here = false;  // a place several paths lead to, written in this switch (not in one around it)
};

struct Catch {
    std::vector<std::string> types;  // internal names; empty: Throwable
    V var;
    List body;
};

struct Stmt {
    S kind = S::Expr;
    E e;                       // expression, condition, value, lock, switch value
    E second;                  // For: the update; Assert: the message; Try: the resource's value
    E init;                    // For
    V var;                     // ForEach, a Try's resource
    int node = -1;             // Block, Loop, Jump: the graph node it stands for
    bool cont = false;         // Jump: to the start of a loop
    int target = 0;            // Jump: the place it goes to
    int after = 0, again = 0;  // Block, Loop, Switch: the places `break` and `continue` go to
    bool labelled = false;     // Block, Loop, Switch: a jump names it. Jump: names its target
    int label = 0;
    Loop loop = Loop::Forever;
    TryKind try_kind = TryKind::Plain;
    bool has_finally = false;
    bool declares = false;     // Expr, For: the assignment declares its variable
    std::vector<V> before;     // variables declared before the statement
    List body, other;          // other: else, finally
    std::vector<Case> cases;
    std::vector<Catch> catches;

    Stmt() = default;
    Stmt(S k, E x) : kind(k), e(std::move(x)) {}
};

/// Bounds shared by everything done for one class file: work, and nesting (the job threads have small stacks).
struct Budget {
    std::int64_t work = 60'000'000;
    int depth = 0;
    static constexpr int kMaxDepth = 220;
    static constexpr std::size_t kMaxSize = 200'000;
    static constexpr int kMaxExpr = 120;
    std::vector<std::string> lambdas;  // the lambda methods being written, outermost first
    void spend(std::int64_t n = 1) {
        if ((work -= n) < 0) {
            throw Unsupported("it is too complex");
        }
    }
};
struct Deeper {
    Budget& b;
    explicit Deeper(Budget& budget) : b(budget) {
        if (b.depth >= Budget::kMaxDepth) {
            throw Unsupported("it is nested too deeply");
        }
        ++b.depth;
    }
    ~Deeper() { --b.depth; }
    Deeper(const Deeper&) = delete;
    Deeper& operator=(const Deeper&) = delete;
};

struct Method {
    std::vector<V> params;  // without `this`
    List body;
};

/// The parameter descriptors of a method descriptor and its return type ("V" for void). Throws BadClass.
std::vector<std::string> parameters(const std::string& desc);
std::string return_type(const std::string& desc);

/// The method's statements. Throws Unsupported (or BadClass) when it can't be written as Java.
Method decompile_method(const ClassFile& c, const Member& m, Budget& budget);
/// The method's bytecode, a line per instruction.
std::string bytecode_listing(const ClassFile& c, const Member& m, std::size_t max_lines);

// helpers both sides use
bool is_boolean(const Expr& e);
E make_not(const E& e);
bool is_local(const E& e, const V& v);

/// Calls `f` for each expression in `e`, itself included (`e` may be null); a lambda's body too.
template <class F>
void each_expr(const E& e, F&& f);
/// Calls `f` for each expression in the statements, in their order.
template <class F>
void each_expr(const List& list, F&& f);

template <class F>
void each_expr(const E& e, F&& f) {
    if (!e) {
        return;
    }
    f(e);
    for (const E& x : e->a) {
        each_expr(x, f);
    }
    if (e->body) {
        each_expr(*e->body, f);
    }
}
template <class F>
void each_expr(const List& list, F&& f) {
    for (const Stmt& s : list) {
        each_expr(s.init, f);
        each_expr(s.e, f);
        each_expr(s.second, f);
        each_expr(s.body, f);
        for (const Case& c : s.cases) {
            each_expr(c.body, f);
        }
        for (const Catch& c : s.catches) {
            each_expr(c.body, f);
        }
        each_expr(s.other, f);
    }
}

}  // namespace fileem::java
