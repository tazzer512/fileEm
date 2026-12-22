// A method's bytecode as Java statements. The steps: decode; recognise what the compiler copied around (finally,
// synchronized, try with resources); run each basic block on a stack of expressions, folding short-circuit conditions
// and ?: on the way; then order the graph by its dominator tree (N. Ramsey, "Beyond Relooper", 2022) into nested
// statements where every jump is a `break` or `continue` of an enclosing one, and simplify those into while, for, else
// and so on. Whatever doesn't fit throws Unsupported: that method is shown as bytecode, never as wrong Java.
#include "core/java_ast.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <set>
#include <utility>

namespace fileem::java {

namespace {

[[noreturn]] void unsupported(const char* why) {
    throw Unsupported(why);
}

std::size_t z(int i) {
    return static_cast<std::size_t>(i);
}

// ---- instructions ----

struct Ins {
    int pc = 0, next = 0;
    std::uint8_t op = 0;
    int a = 0, b = 0;  // operand: constant index, slot, value, jump target
    std::vector<std::pair<std::int64_t, int>> cases;
    int fallback = 0;          // switch default
    bool nop = false;          // taken care of elsewhere
    bool end_finally = false;  // "rethrow what was caught": the end of a finally block
};

const char* const kNames[] = {
    "nop", "aconst_null", "iconst_m1", "iconst_0", "iconst_1", "iconst_2", "iconst_3", "iconst_4", "iconst_5",
    "lconst_0", "lconst_1", "fconst_0", "fconst_1", "fconst_2", "dconst_0", "dconst_1", "bipush", "sipush", "ldc",
    "ldc_w", "ldc2_w", "iload", "lload", "fload", "dload", "aload", "iload_0", "iload_1", "iload_2", "iload_3",
    "lload_0", "lload_1", "lload_2", "lload_3", "fload_0", "fload_1", "fload_2", "fload_3", "dload_0", "dload_1",
    "dload_2", "dload_3", "aload_0", "aload_1", "aload_2", "aload_3", "iaload", "laload", "faload", "daload", "aaload",
    "baload", "caload", "saload", "istore", "lstore", "fstore", "dstore", "astore", "istore_0", "istore_1", "istore_2",
    "istore_3", "lstore_0", "lstore_1", "lstore_2", "lstore_3", "fstore_0", "fstore_1", "fstore_2", "fstore_3",
    "dstore_0", "dstore_1", "dstore_2", "dstore_3", "astore_0", "astore_1", "astore_2", "astore_3", "iastore",
    "lastore", "fastore", "dastore", "aastore", "bastore", "castore", "sastore", "pop", "pop2", "dup", "dup_x1",
    "dup_x2", "dup2", "dup2_x1", "dup2_x2", "swap", "iadd", "ladd", "fadd", "dadd", "isub", "lsub", "fsub", "dsub",
    "imul", "lmul", "fmul", "dmul", "idiv", "ldiv", "fdiv", "ddiv", "irem", "lrem", "frem", "drem", "ineg", "lneg",
    "fneg", "dneg", "ishl", "lshl", "ishr", "lshr", "iushr", "lushr", "iand", "land", "ior", "lor", "ixor", "lxor",
    "iinc", "i2l", "i2f", "i2d", "l2i", "l2f", "l2d", "f2i", "f2l", "f2d", "d2i", "d2l", "d2f", "i2b", "i2c", "i2s",
    "lcmp", "fcmpl", "fcmpg", "dcmpl", "dcmpg", "ifeq", "ifne", "iflt", "ifge", "ifgt", "ifle", "if_icmpeq",
    "if_icmpne", "if_icmplt", "if_icmpge", "if_icmpgt", "if_icmple", "if_acmpeq", "if_acmpne", "goto", "jsr", "ret",
    "tableswitch", "lookupswitch", "ireturn", "lreturn", "freturn", "dreturn", "areturn", "return", "getstatic",
    "putstatic", "getfield", "putfield", "invokevirtual", "invokespecial", "invokestatic", "invokeinterface",
    "invokedynamic", "new", "newarray", "anewarray", "arraylength", "athrow", "checkcast", "instanceof",
    "monitorenter", "monitorexit", "wide", "multianewarray", "ifnull", "ifnonnull", "goto_w", "jsr_w"};
constexpr int kOps = static_cast<int>(std::size(kNames));

enum Op : std::uint8_t {
    ILOAD = 21, ALOAD = 25, ISTORE = 54, ASTORE = 58, POP = 87, IINC = 132, IFEQ = 153, IFNE = 154, ICMPEQ = 159,
    ACMPEQ = 165, ACMPNE = 166, GOTO = 167, JSR = 168, RET = 169, TABLESWITCH = 170, LOOKUPSWITCH = 171,
    IRETURN = 172, RETURN = 177, GETSTATIC = 178, INVOKEVIRTUAL = 182, INVOKESPECIAL = 183, INVOKESTATIC = 184,
    INVOKEINTERFACE = 185, INVOKEDYNAMIC = 186, NEW = 187, ATHROW = 191, MONITORENTER = 194, MONITOREXIT = 195,
    IFNULL = 198, IFNONNULL = 199
};

bool is_load(int op) { return op >= ILOAD && op <= ALOAD; }
bool is_store(int op) { return op >= ISTORE && op <= ASTORE; }
bool is_if(int op) { return (op >= IFEQ && op <= ACMPNE) || op == IFNULL || op == IFNONNULL; }
bool is_switch(int op) { return op == TABLESWITCH || op == LOOKUPSWITCH; }
bool is_end(int op) { return (op >= IRETURN && op <= RETURN) || op == ATHROW; }

/// Short forms become their long ones (aload_1: aload 1), goto_w: goto.
std::vector<Ins> decode(std::span<const std::uint8_t> code) {
    std::vector<Ins> out;
    const auto n = static_cast<int>(code.size());
    int at = 0;
    const auto u1 = [&] {
        if (at >= n) {
            throw BadClass("the code ends early");
        }
        return static_cast<int>(code[z(at++)]);
    };
    const auto u2 = [&] {
        const int h = u1();
        return (h << 8) | u1();
    };
    const auto s2 = [&] { return static_cast<int>(static_cast<std::int16_t>(u2())); };
    const auto s4 = [&] {
        const auto h = static_cast<std::uint32_t>(u2());
        return static_cast<std::int32_t>((h << 16) | static_cast<std::uint32_t>(u2()));
    };
    const auto target = [&](std::int64_t from, std::int64_t offset) {
        const std::int64_t t = from + offset;
        if (t < 0 || t >= n) {
            throw BadClass("a jump leaves the code");
        }
        return static_cast<int>(t);
    };
    while (at < n) {
        Ins i;
        i.pc = at;
        int op = u1();
        if (op >= kOps) {
            throw BadClass("the code holds an unknown instruction");
        }
        if (op >= 26 && op <= 45) {
            i.a = (op - 26) % 4;
            op = ILOAD + (op - 26) / 4;
        } else if (op >= 59 && op <= 78) {
            i.a = (op - 59) % 4;
            op = ISTORE + (op - 59) / 4;
        } else if (is_load(op) || is_store(op) || op == RET || op == 18 || op == 188) {
            i.a = u1();
        } else if (op == 16) {
            i.a = static_cast<std::int8_t>(u1());
        } else if (op == 17) {
            i.a = s2();
        } else if (op == IINC) {
            i.a = u1();
            i.b = static_cast<std::int8_t>(u1());
        } else if (is_if(op) || op == GOTO || op == JSR) {
            i.a = target(i.pc, s2());
        } else if (op == 200 || op == 201) {
            i.a = target(i.pc, s4());
            op = op == 200 ? GOTO : JSR;
        } else if (op == 19 || op == 20 || (op >= GETSTATIC && op <= NEW) || op == 189 || op == 192 || op == 193) {
            i.a = u2();
            if (op == INVOKEINTERFACE || op == INVOKEDYNAMIC) {
                (void)u2();
            }
        } else if (op == 197) {
            i.a = u2();
            i.b = u1();
        } else if (op == 196) {  // wide
            op = u1();
            i.a = u2();
            if (op == IINC) {
                i.b = s2();
            } else if (!is_load(op) && !is_store(op) && op != RET) {
                throw BadClass("the code holds an unknown instruction");
            }
        } else if (is_switch(op)) {
            while (at % 4 != 0) {
                (void)u1();
            }
            i.fallback = target(i.pc, s4());
            const std::int64_t low = s4();
            const std::int64_t count = op == TABLESWITCH ? std::int64_t{s4()} - low + 1 : low;
            if (count < 0 || count > (n - at) / 4) {
                throw BadClass("a switch is damaged");
            }
            for (std::int64_t k = 0; k < count; ++k) {
                const std::int64_t value = op == TABLESWITCH ? low + k : s4();
                i.cases.emplace_back(value, target(i.pc, s4()));
            }
        }
        i.op = static_cast<std::uint8_t>(op);
        i.next = at;
        out.push_back(std::move(i));
    }
    return out;
}

struct Handler {
    int start = 0, end = 0, target = 0;
    std::string type;  // internal name; empty: any
};

struct Debug {
    int start = 0, end = 0, slot = 0;
    std::string name, desc, signature;
};

struct Code {
    std::vector<Ins> ins;
    std::vector<int> index;  // pc -> instruction, -1 inside one
    std::vector<Handler> handlers;
    std::vector<Debug> debug;
    int at(int pc) const {
        if (pc < 0 || z(pc) >= index.size() || index[z(pc)] < 0) {
            throw BadClass("a jump lands inside an instruction");
        }
        return index[z(pc)];
    }
};

Code read_code(const ClassFile& c, const Member& m) {
    const Attribute* attribute = find(m.attributes, "Code");
    if (attribute == nullptr) {
        throw BadClass("the method has no code");
    }
    Reader in(attribute->data);
    (void)in.u4();  // max stack and locals
    const std::uint32_t size = in.u4();
    if (size > 65535) {
        throw BadClass("the method is too long");
    }
    Code out;
    out.ins = decode(in.take(size));
    out.index.assign(size, -1);
    for (std::size_t i = 0; i < out.ins.size(); ++i) {
        out.index[z(out.ins[i].pc)] = static_cast<int>(i);
    }
    for (int n = in.u2(); n > 0; --n) {
        Handler h;
        h.start = in.u2();
        h.end = in.u2();
        h.target = in.u2();
        if (const auto type = in.u2(); type != 0) {
            h.type = c.class_name(type);
        }
        if (h.end > static_cast<int>(size)) {
            throw BadClass("an exception range leaves the code");
        }
        (void)out.at(h.start);
        (void)out.at(h.target);
        if (h.end < static_cast<int>(size)) {
            (void)out.at(h.end);
        }
        out.handlers.push_back(std::move(h));
    }
    for (const Attribute& a : read_attributes(in, c)) {
        const bool generic = a.name == "LocalVariableTypeTable";
        if (!generic && a.name != "LocalVariableTable") {
            continue;
        }
        Reader t(a.data);
        for (int n = t.u2(); n > 0; --n) {
            Debug d;
            d.start = t.u2();
            d.end = d.start + t.u2();
            d.name = c.utf8(t.u2());
            (generic ? d.signature : d.desc) = c.utf8(t.u2());
            d.slot = t.u2();
            const auto known = std::find_if(out.debug.begin(), out.debug.end(), [&](const Debug& o) {
                return o.slot == d.slot && o.start == d.start && o.end == d.end;
            });
            if (known == out.debug.end()) {
                if (out.debug.size() < 4000) {
                    out.debug.push_back(std::move(d));
                }
            } else {
                (generic ? known->signature : known->desc) = generic ? d.signature : d.desc;
            }
        }
    }
    std::erase_if(out.debug, [](const Debug& d) { return d.desc.empty(); });
    return out;
}

// ---- expressions ----

/// Takes `x` as part of `e`. Bounds what every walk over an expression costs: a damaged file can nest and repeat them.
void hold(Expr& e, const E& x) {
    if (x->kind == X::New && !x->flag) {
        throw Unsupported("an object's construction can't be followed");
    }
    x->held = true;
    e.depth = std::max(e.depth, x->depth + 1);
    e.size += x->size;
    if (e.depth > Budget::kMaxExpr || e.size > Budget::kMaxSize) {
        throw Unsupported("an expression is nested too deeply");
    }
}

E expr(X kind, std::string type, std::vector<E> a = {}) {
    auto e = std::make_shared<Expr>();
    e->kind = kind;
    e->type = std::move(type);
    for (const E& x : a) {
        hold(*e, x);
    }
    e->a = std::move(a);
    return e;
}

E number(std::int64_t v, std::string type = "I") {
    E e = expr(X::Number, std::move(type));
    e->number = v;
    return e;
}

E local(const V& v) {
    E e = expr(X::Local, v->type);
    e->var = v;
    return e;
}

E binary(std::string op, std::string type, E a, E b) {
    E e = expr(X::Binary, std::move(type), {std::move(a), std::move(b)});
    e->op = std::move(op);
    return e;
}

const std::string& type_of(const E& e) {
    return e->kind == X::Local ? e->var->type : e->type;
}

bool is_int_const(const E& e, std::int64_t v) {
    return e->kind == X::Number && e->number == v && e->type != "F" && e->type != "D";
}

bool wide(const E& e) {
    return type_of(e) == "J" || type_of(e) == "D";
}

bool is_test(const std::string& op) {
    return op == "&&" || op == "||" || op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
}

/// 0, 1 or a choice between them: could be a boolean.
bool is_bit(const E& e) {
    return is_int_const(e, 0) || is_int_const(e, 1) || (e->kind == X::Ternary && is_bit(e->a[1]) && is_bit(e->a[2]));
}

/// Evaluating it twice, later or never makes no difference (variables apart).
bool pure(const E& e) {
    switch (e->kind) {
        case X::Number:
        case X::String:
        case X::Null:
        case X::ClassLiteral:
        case X::This:
        case X::Local:
            return true;
        case X::New:
            return !e->flag;  // not constructed yet: only a place on the stack
        case X::Cast:
            if (e->desc.size() != 1) {
                return false;  // can throw
            }
            break;
        case X::Binary:
            if (e->op == "/" || e->op == "%") {
                return false;
            }
            break;
        case X::Unary:
        case X::Ternary:
        case X::Compare:
            break;
        default:
            return false;
    }
    return std::all_of(e->a.begin(), e->a.end(), pure);
}

bool reads(const E& e, const V& v) {
    return e->var == v || std::any_of(e->a.begin(), e->a.end(), [&](const E& x) { return reads(x, v); });
}

void assigned(const E& e, std::vector<V>& out) {
    if ((e->kind == X::Assign || e->kind == X::Increment) && e->a[0]->kind == X::Local) {
        out.push_back(e->a[0]->var);
    }
    for (const E& x : e->a) {
        assigned(x, out);
    }
}

bool same_simple(const E& a, const E& b) {
    return a == b || (a->kind == X::Local && b->kind == X::Local && a->var == b->var) ||
           (a->kind == X::This && b->kind == X::This) ||
           (a->kind == X::Number && b->kind == X::Number && a->type == b->type && a->number == b->number);
}

/// Whether both name the same variable, field or array element (their operands being the same objects).
bool same_place(const E& a, const E& b) {
    if (a->kind != b->kind) {
        return false;
    }
    if (a->kind == X::Local) {
        return a->var == b->var;
    }
    if (a->kind == X::Field) {
        return a->owner == b->owner && a->name == b->name && a->flag == b->flag &&
               (a->flag || same_simple(a->a[0], b->a[0]));
    }
    return a->kind == X::Index && same_simple(a->a[0], b->a[0]) && same_simple(a->a[1], b->a[1]);
}

const char* flipped(const std::string& op) {
    return op == "==" ? "!=" : op == "!=" ? "==" : op == "<" ? ">=" : op == ">=" ? "<" : op == ">" ? "<=" : ">";
}

/// "x != 0" and "!x" around a test: what is tested; `positive` turns with each.
E tested(E e, bool& positive) {
    for (;;) {
        if (e->kind == X::Unary && e->op == "!") {
            positive = !positive;
            e = E(e->a[0]);
        } else if (e->kind == X::Binary && (e->op == "==" || e->op == "!=") && is_int_const(e->a[1], 0)) {
            positive = e->op == "!=" ? positive : !positive;
            e = E(e->a[0]);
        } else {
            return e;
        }
    }
}

/// "v = ...;" (not "v += ...;").
bool stores(const Stmt& s) {
    return s.kind == S::Expr && s.e->kind == X::Assign && s.e->op.empty() && s.e->a[0]->kind == X::Local;
}
bool stores(const Stmt& s, const V& v) {
    return stores(s) && s.e->a[0]->var == v;
}

}  // namespace

bool is_boolean(const Expr& e) {
    const auto bit = [](const E& x) { return is_int_const(x, 0) || is_int_const(x, 1); };
    switch (e.kind) {
        case X::Local:
            return e.var->type == "Z";
        case X::InstanceOf:
            return true;
        case X::Unary:
            return e.op == "!";
        case X::Binary: {
            if (is_test(e.op)) {
                return true;
            }
            if (e.op == "&" || e.op == "|" || e.op == "^") {
                const bool a = is_boolean(*e.a[0]), b = is_boolean(*e.a[1]);
                return (a && b) || (a && bit(e.a[1])) || (b && bit(e.a[0]));
            }
            return false;
        }
        case X::Ternary: {
            const auto ok = [&](const E& x) { return is_boolean(*x) || bit(x); };
            return ok(e.a[1]) && ok(e.a[2]) && (is_boolean(*e.a[1]) || is_boolean(*e.a[2]));
        }
        case X::Assign:
            return is_boolean(*e.a[0]);
        default:
            return e.type == "Z";
    }
}

E make_not(const E& e) {
    if (e->kind == X::Unary && e->op == "!") {
        return e->a[0];
    }
    if (e->kind == X::Binary) {
        const std::string& op = e->op;
        // !(a < b) isn't a >= b when either is NaN
        const auto real = [](const E& x) { return type_of(x) == "F" || type_of(x) == "D"; };
        if (op == "&&" || op == "||") {
            return binary(op == "&&" ? "||" : "&&", "Z", make_not(e->a[0]), make_not(e->a[1]));
        }
        if (op == "==" || op == "!=" || (is_test(op) && !real(e->a[0]) && !real(e->a[1]))) {
            return binary(flipped(op), "Z", e->a[0], e->a[1]);
        }
    }
    E n = expr(X::Unary, "Z", {e});
    n->op = "!";
    return n;
}

bool is_local(const E& e, const V& v) {
    return e && e->kind == X::Local && e->var == v;
}

std::vector<std::string> parameters(const std::string& desc) {
    std::vector<std::string> out;
    if (desc.empty() || desc[0] != '(') {
        throw BadClass("a method's type is damaged");
    }
    std::size_t at = 1;
    while (at < desc.size() && desc[at] != ')') {
        const std::size_t from = at;
        while (at < desc.size() && desc[at] == '[') {
            ++at;
        }
        if (at < desc.size() && desc[at] == 'L') {
            at = desc.find(';', at);
        }
        if (at >= desc.size()) {
            break;
        }
        ++at;
        out.push_back(desc.substr(from, at - from));
    }
    if (at >= desc.size() || at + 1 >= desc.size()) {
        throw BadClass("a method's type is damaged");
    }
    return out;
}

std::string return_type(const std::string& desc) {
    const auto close = desc.rfind(')');
    if (close == std::string::npos || close + 1 >= desc.size()) {
        throw BadClass("a method's type is damaged");
    }
    return desc.substr(close + 1);
}

namespace {

// ---- one method ----

/// A protected range with its handlers, and what it stands for.
struct Region {
    std::vector<std::pair<int, int>> ranges;  // pcs [from, to)
    struct H {
        std::vector<std::string> types;
        int target = 0;
    };
    std::vector<H> handlers;
    TryKind kind = TryKind::Plain;
    bool finally = false;
    int slot = -1;                // Lock, Resource: the variable's slot
    std::map<int, int> redirect;  // an exit that starts a copy of the finally block -> what follows it
    int start = 0;
    int id = 0;
    std::vector<bool> blocks;
    std::size_t size = 0;
    bool dead = false;
    bool covers(int pc) const {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& r) { return pc >= r.first && pc < r.second; });
    }
};

struct Block {
    int first = 0, last = 0;  // instructions, inclusive
    std::vector<int> succ;    // an if: the target, then the next; a switch: the cases, then the default
    std::vector<std::vector<int>> left;  // by successor: regions (their `id`) left on the way, even to come back in
    bool reached = false;
};

struct Node {
    enum class Kind { Block, Try, Loop } kind = Kind::Block;
    int block = -1, region = -1;
    int inner = -1;  // the innermost region it is in
    int pc = 0;
    std::vector<int> succ;
    std::vector<int> also;  // edges that only shape the order: what must not end up inside
    List stmts;
    enum class Term { None, Goto, If, Switch } term = Term::None;
    E cond;
    std::vector<E> out;  // the stack at its end
    bool done = false, gone = false;
    bool ends_finally = false;
};

class Decompiler {
public:
    Decompiler(const ClassFile& c, const Member& m, Budget& budget)
        : c_(c), m_(m), budget_(budget), code_(read_code(c, m)) {}
    ~Decompiler() { forget_stores(); }
    Decompiler(const Decompiler&) = delete;
    Decompiler& operator=(const Decompiler&) = delete;

    Method run() {
        if (code_.ins.empty()) {
            throw BadClass("the method has no code");
        }
        for (const Ins& i : code_.ins) {
            if (i.op == JSR || i.op == RET) {
                unsupported("it was made by a very old compiler (jsr)");
            }
        }
        drop_generated();
        find_regions();
        make_blocks();
        find_variables();
        // an expression that is needed twice is computed into a variable first: found out by trying
        for (int tries = 0;; ++tries) {
            if (tries == 40) {
                unsupported("its expressions can't be told apart");
            }
            reset();
            build_nodes();
            simulate();
            if (!find_twice()) {
                break;
            }
        }
        settle_types();
        order();
        Method out;
        written_.assign(nodes_.size(), false);
        tree(entry_, out.body, 0);
        for (const int x : rpo_) {
            if (!written_[z(x)]) {
                unsupported("part of it can't be placed");
            }
        }
        const int end = place();
        simplify(out.body, end);
        std::vector<Stmt*> around;
        express(out.body, around, end);
        unwrap(out.body);
        tidy(out.body);
        out.params = params_;
        return out;
    }

private:
    // ---- the compiler's copies: finally, synchronized, try with resources ----

    const Ins& ins(int i) const {
        if (i < 0 || z(i) >= code_.ins.size()) {
            unsupported("its code runs off the end");
        }
        return code_.ins[z(i)];
    }
    /// The instruction at `i` after following plain jumps.
    int skip_jumps(int i) const {
        for (int n = 0; n < 100 && ins(i).op == GOTO; ++n) {
            i = code_.at(ins(i).a);
        }
        return i;
    }

    /// Checks the compiler adds that the source doesn't show.
    void drop_generated() {
        std::set<int> targets;
        for (const Ins& i : code_.ins) {
            if (is_if(i.op) || i.op == GOTO) {
                targets.insert(i.a);
            }
            for (const auto& c : i.cases) {
                targets.insert(c.second);
            }
            targets.insert(i.fallback);
        }
        for (std::size_t i = 0; i + 1 < code_.ins.size(); ++i) {
            Ins& a = code_.ins[i];
            Ins& b = code_.ins[i + 1];
            if (targets.count(b.pc) != 0) {
                continue;
            }
            if (a.op >= 2 && a.op <= 8 && (b.op == IFEQ || b.op == IFNE)) {  // always true (record patterns)
                a.nop = true;
                b.a = (a.op == 3) == (b.op == IFEQ) ? b.a : b.next;
                b.op = GOTO;
            } else if (a.op == 89 && i + 2 < code_.ins.size() && code_.ins[i + 2].op == POP &&
                       (b.op == INVOKESTATIC || b.op == INVOKEVIRTUAL)) {  // x::m and x.new T() check x for null
                const Ref r = c_.ref(z(b.a));
                if ((b.op == INVOKESTATIC && r.owner == "java/util/Objects" && r.name == "requireNonNull" &&
                     r.desc == "(Ljava/lang/Object;)Ljava/lang/Object;") ||
                    (b.op == INVOKEVIRTUAL && r.name == "getClass")) {
                    a.nop = b.nop = code_.ins[i + 2].nop = true;
                }
            }
        }
        // a record pattern wraps what the record's own method throws: the pattern's business
        std::erase_if(code_.handlers, [&](const Handler& h) {
            const std::size_t at = z(code_.at(h.target));
            return h.type == "java/lang/Throwable" && at + 7 < code_.ins.size() && ins(code_.at(h.target)).op == ASTORE &&
                   code_.ins[at + 1].op == NEW && c_.class_name(z(code_.ins[at + 1].a)) == "java/lang/MatchException" &&
                   code_.ins[at + 7].op == ATHROW;
        });
    }

    void find_regions() {
        for (const Handler& h : code_.handlers) {
            int end = h.end;
            if (h.target >= h.start && h.target < end) {
                end = h.target;  // a handler never guards itself
            }
            if (h.start >= end) {
                continue;
            }
            // the same handler for several ranges (or types): one region
            const auto known = std::find_if(regions_.begin(), regions_.end(),
                                            [&](const Region& r) { return r.handlers[0].target == h.target; });
            if (known != regions_.end()) {
                const std::pair<int, int> range{h.start, end};
                if (std::find(known->ranges.begin(), known->ranges.end(), range) == known->ranges.end()) {
                    known->ranges.push_back(range);
                }
                auto& types = known->handlers[0].types;
                if (std::find(types.begin(), types.end(), h.type) == types.end()) {
                    types.push_back(h.type);
                }
                continue;
            }
            if (regions_.size() >= 300) {
                unsupported("it has too many exception handlers");
            }
            Region r;
            r.ranges.emplace_back(h.start, end);
            r.handlers.push_back({{h.type}, h.target});
            regions_.push_back(std::move(r));
        }
        for (Region& r : regions_) {
            std::sort(r.ranges.begin(), r.ranges.end());
            auto& types = r.handlers[0].types;
            if (std::find(types.begin(), types.end(), std::string()) != types.end()) {
                types.clear();
            }
            r.start = r.ranges[0].first;
        }
        // several catches of one try guard the same ranges
        for (std::size_t i = 0; i < regions_.size(); ++i) {
            for (std::size_t j = i + 1; j < regions_.size();) {
                if (regions_[j].ranges == regions_[i].ranges && !regions_[j].handlers[0].types.empty() &&
                    !regions_[i].handlers.back().types.empty()) {
                    regions_[i].handlers.push_back(regions_[j].handlers[0]);
                    regions_.erase(regions_.begin() + static_cast<std::ptrdiff_t>(j));
                } else {
                    ++j;
                }
            }
        }
        for (Region& r : regions_) {
            if (r.handlers.size() == 1 && !lock_region(r) && !resource_region(r)) {
                finally_region(r);
            }
        }
    }

    /// The instructions control leaves the region's ranges to, each once.
    std::vector<int> exits(const Region& r) const {
        std::set<int> out;
        const auto leave = [&](int pc) {
            if (!r.covers(pc)) {
                out.insert(code_.at(pc));
            }
        };
        for (const auto& range : r.ranges) {
            for (int i = code_.at(range.first); z(i) < code_.ins.size() && ins(i).pc < range.second; ++i) {
                const Ins& x = ins(i);
                if (is_if(x.op) || x.op == GOTO) {
                    leave(x.a);
                }
                for (const auto& c : x.cases) {
                    leave(c.second);
                }
                if (is_switch(x.op)) {
                    leave(x.fallback);
                } else if (x.op != GOTO && !is_end(x.op)) {
                    leave(x.next);
                }
            }
        }
        return {out.begin(), out.end()};
    }

    bool lock_region(Region& r) {
        const int h = code_.at(r.handlers[0].target);
        if (!r.handlers[0].types.empty() || ins(h).op != ASTORE || z(h) + 4 >= code_.ins.size() ||
            ins(h + 1).op != ALOAD || ins(h + 2).op != MONITOREXIT || ins(h + 3).op != ALOAD ||
            ins(h + 3).a != ins(h).a || ins(h + 4).op != ATHROW) {
            return false;
        }
        const int before = code_.at(r.start) - 1;
        if (before < 0 || ins(before).op != MONITORENTER) {
            return false;
        }
        r.slot = ins(h + 1).a;
        for (std::size_t i = 0; i + 1 < code_.ins.size(); ++i) {
            Ins& load = code_.ins[i];
            Ins& leave = code_.ins[i + 1];
            if (r.covers(load.pc) && load.op == ALOAD && load.a == r.slot && leave.op == MONITOREXIT) {
                load.nop = leave.nop = true;
            }
        }
        r.kind = TryKind::Lock;
        r.handlers.clear();
        return true;
    }

    /// "[if (r != null)] r.close();" from instruction `i`: what follows it, or -1.
    int after_close(int i, int slot) const {
        i = skip_jumps(i);
        int skip = -1;
        if (ins(i).op == ALOAD && ins(i).a == slot && ins(i + 1).op == IFNULL) {
            skip = skip_jumps(code_.at(ins(i + 1).a));
            i += 2;
        }
        if (ins(i).op != ALOAD || ins(i).a != slot) {
            return -1;
        }
        const Ins& call = ins(i + 1);
        if (call.op != INVOKEVIRTUAL && call.op != INVOKEINTERFACE) {
            return -1;
        }
        const Ref ref = c_.ref(z(call.a));
        if (ref.name != "close" || ref.desc != "()V") {
            return -1;
        }
        return skip >= 0 && skip != skip_jumps(i + 2) ? -1 : i + 2;
    }

    bool resource_region(Region& r) {
        if (r.handlers[0].types != std::vector<std::string>{"java/lang/Throwable"}) {
            return false;
        }
        const int h = code_.at(r.handlers[0].target);
        const std::size_t count = code_.ins.size();
        const int before = code_.at(r.start) - 1;
        if (before < 0 || ins(before).op != ASTORE || ins(h).op != ASTORE || z(h) + 9 >= count) {
            return false;
        }
        const int slot = ins(before).a;
        const int thrown = ins(h).a;
        const int closed = after_close(h + 1, slot);
        if (closed < 0 || z(closed) + 6 >= count || ins(closed).op != GOTO) {
            return false;
        }
        const int x = closed + 1;  // the close itself failed: t.addSuppressed(x)
        if (ins(x).op != ASTORE || ins(x + 1).op != ALOAD || ins(x + 1).a != thrown || ins(x + 2).op != ALOAD ||
            ins(x + 3).op != INVOKEVIRTUAL || c_.ref(z(ins(x + 3).a)).name != "addSuppressed" ||
            ins(x + 4).op != ALOAD || ins(x + 4).a != thrown || ins(x + 5).op != ATHROW) {
            return false;
        }
        std::map<int, int> redirect;
        for (const int e : exits(r)) {
            const int after = after_close(e, slot);
            if (after < 0) {
                return false;
            }
            redirect[ins(e).pc] = ins(after).pc;
        }
        r.kind = TryKind::Resource;
        r.slot = slot;
        r.redirect = std::move(redirect);
        r.handlers.clear();
        return true;
    }

    /// Follows a copy of the finally block at `copy` next to the handler's at `at` (instructions). True when they do
    /// the same until the handler rethrows; `end` is where the copy goes on then.
    bool same_code(int at, int copy, int thrown, int& end, std::set<int>& ends) {
        std::map<int, int> seen, slots;
        std::vector<std::pair<int, int>> todo{{at, copy}};
        end = -1;
        while (!todo.empty()) {
            const int h = skip_jumps(todo.back().first);
            const int x = skip_jumps(todo.back().second);
            todo.pop_back();
            if (ins(h).op == ALOAD && ins(h).a == thrown && ins(h + 1).op == ATHROW) {
                if (end >= 0 && end != x) {
                    return false;
                }
                end = x;
                ends.insert(h);
                continue;
            }
            if (const auto known = seen.find(h); known != seen.end()) {
                if (known->second != x) {
                    return false;
                }
                continue;
            }
            seen[h] = x;
            budget_.spend();
            const Ins& a = ins(h);
            const Ins& b = ins(x);
            if (a.op != b.op || a.cases.size() != b.cases.size()) {
                return false;
            }
            if (is_load(a.op) || is_store(a.op) || a.op == IINC) {
                const auto added = slots.emplace(a.a, b.a);
                if (added.first->second != b.a || a.b != b.b || (added.second && a.a != b.a && !is_store(a.op))) {
                    return false;
                }
            } else if (is_if(a.op)) {
                todo.emplace_back(code_.at(a.a), code_.at(b.a));
            } else if (a.a != b.a) {
                return false;
            }
            for (std::size_t k = 0; k < a.cases.size(); ++k) {
                if (a.cases[k].first != b.cases[k].first) {
                    return false;
                }
                todo.emplace_back(code_.at(a.cases[k].second), code_.at(b.cases[k].second));
            }
            if (is_switch(a.op)) {
                todo.emplace_back(code_.at(a.fallback), code_.at(b.fallback));
            } else if (!is_end(a.op)) {
                todo.emplace_back(h + 1, x + 1);
            }
        }
        return end >= 0;
    }

    void finally_region(Region& r) {
        const int h = code_.at(r.handlers[0].target);
        if (!r.handlers[0].types.empty() || ins(h).op != ASTORE) {
            return;
        }
        const int thrown = ins(h).a;
        std::map<int, int> redirect;
        std::set<int> ends;
        for (const int e : exits(r)) {
            int end = -1;
            if (!same_code(h + 1, e, thrown, end, ends)) {
                return;
            }
            redirect[ins(e).pc] = ins(end).pc;
        }
        if (redirect.empty()) {  // the body never ends normally: compare the block with itself to find its ends
            int end = -1;
            if (!same_code(h + 1, h + 1, thrown, end, ends)) {
                return;
            }
        }
        for (const int e : ends) {
            code_.ins[z(e)].end_finally = true;
        }
        code_.ins[z(h)].nop = true;
        r.finally = true;
        r.redirect = std::move(redirect);
    }

    // ---- basic blocks ----

    int block_at(int pc) const { return block_of_[z(code_.at(pc))]; }

    void make_blocks() {
        const std::size_t n = code_.ins.size();
        std::set<std::size_t> leaders{0};
        const auto lead = [&](int pc) { leaders.insert(z(code_.at(pc))); };
        for (std::size_t i = 0; i < n; ++i) {
            const Ins& x = code_.ins[i];
            if (is_if(x.op) || x.op == GOTO) {
                lead(x.a);
            }
            for (const auto& c : x.cases) {
                lead(c.second);
            }
            if (is_switch(x.op)) {
                lead(x.fallback);
            }
            if (x.end_finally && i + 2 < n) {
                leaders.insert(i + 2);
            }
            if ((is_if(x.op) || x.op == GOTO || is_switch(x.op) || is_end(x.op)) && i + 1 < n) {
                leaders.insert(i + 1);
            }
        }
        for (const Region& r : regions_) {
            for (const auto& range : r.ranges) {
                lead(range.first);
                if (z(range.second) < code_.index.size()) {
                    lead(range.second);
                }
            }
            for (const auto& h : r.handlers) {
                lead(h.target);
            }
            for (const auto& go : r.redirect) {
                lead(go.first);
                lead(go.second);
            }
        }
        if (leaders.size() > 6000) {
            unsupported("it is too long");
        }
        block_of_.assign(n, 0);
        for (auto it = leaders.begin(); it != leaders.end(); ++it) {
            Block b;
            b.first = static_cast<int>(*it);
            b.last = static_cast<int>(std::next(it) == leaders.end() ? n : *std::next(it)) - 1;
            const int end = b.last;
            for (int i = b.first; i <= end; ++i) {
                block_of_[z(i)] = static_cast<int>(blocks_.size());
                if (ins(i).end_finally && b.last == end) {
                    b.last = i;  // the rethrow after it is part of the pattern
                }
            }
            blocks_.push_back(b);
        }
        for (std::size_t k = 0; k < regions_.size(); ++k) {
            regions_[k].id = static_cast<int>(k);
        }
        for (Block& b : blocks_) {
            const Ins& x = ins(b.last);
            const auto to = [&](int pc) {
                b.left.emplace_back();
                b.succ.push_back(block_at(redirected(x.pc, pc, b.left.back())));
            };
            if (x.end_finally || is_end(x.op)) {
                continue;
            }
            if (is_if(x.op) || x.op == GOTO) {
                to(x.a);
            }
            for (const auto& c : x.cases) {
                to(c.second);
            }
            if (is_switch(x.op)) {
                to(x.fallback);
            } else if (x.op != GOTO) {
                if (z(b.last) + 1 >= n) {
                    unsupported("its code runs off the end");
                }
                to(x.next);
            }
        }
        for (Region& r : regions_) {
            r.blocks.assign(blocks_.size(), false);
            for (std::size_t k = 0; k < blocks_.size(); ++k) {
                r.blocks[k] = r.covers(ins(blocks_[k].first).pc);
            }
        }
        reach();
        absorb();
        for (Region& r : regions_) {
            r.size = static_cast<std::size_t>(std::count(r.blocks.begin(), r.blocks.end(), true));
        }
        // inner regions first; they must nest
        std::stable_sort(regions_.begin(), regions_.end(),
                         [](const Region& a, const Region& b) { return a.size < b.size; });
        std::erase_if(regions_, [](const Region& r) { return r.dead || r.size == 0; });
        for (std::size_t i = 0; i < regions_.size(); ++i) {
            for (std::size_t j = i + 1; j < regions_.size(); ++j) {
                bool some = false, all = true;
                for (std::size_t k = 0; k < blocks_.size(); ++k) {
                    if (regions_[i].blocks[k]) {
                        some = some || regions_[j].blocks[k];
                        all = all && regions_[j].blocks[k];
                    }
                }
                budget_.spend(static_cast<std::int64_t>(blocks_.size() / 8 + 1));
                if (some && !all) {
                    unsupported("its exception ranges overlap");
                }
            }
        }
    }

    /// Where a jump from `from` to `to` (pcs) really goes: past the copies of the finally blocks it leaves.
    int redirected(int from, int to, std::vector<int>& left) const {
        std::vector<bool> used(regions_.size(), false);
        for (bool moved = true; moved;) {
            moved = false;
            for (std::size_t k = 0; k < regions_.size(); ++k) {
                const Region& r = regions_[k];
                if (used[k] || !r.covers(from) || r.covers(to)) {
                    continue;
                }
                if (const auto it = r.redirect.find(to); it != r.redirect.end()) {
                    used[k] = true;
                    left.push_back(r.id);
                    to = it->second;
                    moved = true;
                    break;
                }
            }
        }
        return to;
    }

    void reach() {
        std::vector<int> todo{0};
        blocks_[0].reached = true;
        const auto add = [&](int b) {
            if (!blocks_[z(b)].reached) {
                blocks_[z(b)].reached = true;
                todo.push_back(b);
            }
        };
        while (!todo.empty()) {
            const std::size_t b = z(todo.back());
            todo.pop_back();
            for (const int s : blocks_[b].succ) {
                add(s);
            }
            for (const Region& r : regions_) {
                if (r.blocks[b]) {
                    for (const auto& h : r.handlers) {
                        add(block_at(h.target));
                    }
                }
            }
        }
        for (Region& r : regions_) {
            bool any = false;
            for (std::size_t k = 0; k < blocks_.size(); ++k) {
                r.blocks[k] = r.blocks[k] && blocks_[k].reached;
                any = any || r.blocks[k];
            }
            r.dead = !any;
        }
    }

    /// "return x" after a protected range belongs in the try: it can't throw, and its value was computed there.
    void absorb() {
        std::vector<std::vector<std::size_t>> pred(blocks_.size());
        for (std::size_t k = 0; k < blocks_.size(); ++k) {
            if (blocks_[k].reached) {
                for (const int s : blocks_[k].succ) {
                    pred[z(s)].push_back(k);
                }
            }
        }
        std::vector<bool> quiet(blocks_.size(), false);
        for (std::size_t k = 0; k < blocks_.size(); ++k) {
            const Block& b = blocks_[k];
            const int end = ins(b.last).op;
            quiet[k] = b.reached && !pred[k].empty() && end >= IRETURN && end <= RETURN;
            for (int i = b.first; i < b.last && quiet[k]; ++i) {
                const Ins& x = ins(i);
                quiet[k] = x.nop || x.op <= 20 || is_load(x.op) || is_store(x.op);
            }
        }
        for (const Region& r : regions_) {
            for (const auto& h : r.handlers) {
                quiet[z(block_at(h.target))] = false;
            }
        }
        for (std::size_t k = 0; k < blocks_.size(); ++k) {
            for (Region& r : regions_) {
                if (quiet[k] && !r.dead && !r.blocks[k] &&
                    std::all_of(pred[k].begin(), pred[k].end(), [&](std::size_t p) { return r.blocks[p]; })) {
                    r.blocks[k] = true;
                }
            }
        }
    }

    // ---- local variables: a slot is used for several, told apart by which stores reach which loads ----

    struct Access {
        int def = -1;  // the store's own definition
        int use = -1;  // a definition that reaches the load
        int debug = -1;
    };

    int find_debug(int slot, int pc) const {
        for (std::size_t i = 0; i < code_.debug.size(); ++i) {
            const Debug& d = code_.debug[i];
            if (d.slot == slot && pc >= d.start && pc < d.end) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    int root(int d) {
        while (parent_[z(d)] != d) {
            parent_[z(d)] = parent_[z(parent_[z(d)])];
            d = parent_[z(d)];
        }
        return d;
    }
    void join(int a, int b) { parent_[z(root(a))] = root(b); }

    void find_variables() {
        std::vector<int> slot_of;  // by definition
        std::map<int, std::vector<int>> defs;
        const auto define = [&](int slot) {
            const int d = static_cast<int>(slot_of.size());
            slot_of.push_back(slot);
            defs[slot].push_back(d);
            return d;
        };
        int slot = 0;
        if ((m_.access & AccStatic) == 0) {
            define(slot++);
        }
        for (const std::string& t : parameters(m_.desc)) {
            param_types_.push_back(t);
            define(slot);
            slot += t == "J" || t == "D" ? 2 : 1;
        }
        const std::size_t given = slot_of.size();
        access_.assign(code_.ins.size(), {});
        for (std::size_t i = 0; i < code_.ins.size(); ++i) {
            const Ins& x = code_.ins[i];
            if (is_store(x.op) || x.op == IINC) {
                access_[i].def = define(x.a);
                access_[i].debug = find_debug(x.a, is_store(x.op) ? x.next : x.pc);
            } else if (is_load(x.op)) {
                access_[i].debug = find_debug(x.a, x.pc);
            }
        }
        const std::size_t total = slot_of.size();
        if (total * blocks_.size() > 48'000'000) {
            unsupported("it is too long");
        }
        parent_.resize(total);
        for (std::size_t d = 0; d < total; ++d) {
            parent_[d] = static_cast<int>(d);
        }
        using Words = std::vector<std::uint64_t>;
        const std::size_t words = total / 64 + 1;
        std::vector<Words> in(blocks_.size(), Words(words, 0));
        const auto set = [](Words& w, int d) { w[z(d) / 64] |= std::uint64_t{1} << (d % 64); };
        const auto clear = [](Words& w, int d) { w[z(d) / 64] &= ~(std::uint64_t{1} << (d % 64)); };
        const auto has = [](const Words& w, int d) { return ((w[z(d) / 64] >> (d % 64)) & 1) != 0; };
        for (std::size_t d = 0; d < given; ++d) {
            set(in[0], static_cast<int>(d));
        }
        std::vector<std::size_t> todo;
        std::vector<bool> queued(blocks_.size(), true);
        for (std::size_t k = blocks_.size(); k-- > 0;) {
            todo.push_back(k);
        }
        const auto flow = [&](int to, const Words& w) {
            bool changed = false;
            Words& t = in[z(to)];
            for (std::size_t i = 0; i < words; ++i) {
                const std::uint64_t v = t[i] | w[i];
                changed = changed || v != t[i];
                t[i] = v;
            }
            if (changed && !queued[z(to)]) {
                queued[z(to)] = true;
                todo.push_back(z(to));
            }
        };
        while (!todo.empty()) {
            const std::size_t k = todo.back();
            todo.pop_back();
            queued[k] = false;
            if (!blocks_[k].reached) {
                continue;
            }
            budget_.spend(static_cast<std::int64_t>(words) + blocks_[k].last - blocks_[k].first);
            Words now = in[k], thrown = in[k];
            for (int i = blocks_[k].first; i <= blocks_[k].last; ++i) {
                if (const int d = access_[z(i)].def; d >= 0) {
                    for (const int o : defs[ins(i).a]) {
                        clear(now, o);
                    }
                    set(now, d);
                    set(thrown, d);
                }
            }
            for (const int s : blocks_[k].succ) {
                flow(s, now);
            }
            for (const Region& r : regions_) {
                if (r.blocks[k]) {
                    for (const auto& h : r.handlers) {
                        flow(block_at(h.target), thrown);
                    }
                }
            }
        }
        std::map<int, int> by_debug;
        const auto same_debug = [&](int d, int entry) {
            if (entry >= 0) {
                const auto added = by_debug.emplace(entry, d);
                if (!added.second) {
                    join(d, added.first->second);
                }
            }
        };
        for (std::size_t d = 0; d < given; ++d) {
            same_debug(static_cast<int>(d), find_debug(slot_of[d], 0));
        }
        for (std::size_t k = 0; k < blocks_.size(); ++k) {
            if (!blocks_[k].reached) {
                continue;
            }
            Words now = in[k];
            for (int i = blocks_[k].first; i <= blocks_[k].last; ++i) {
                const Ins& x = ins(i);
                Access& a = access_[z(i)];
                if (is_load(x.op) || x.op == IINC) {
                    for (const int d : defs[x.a]) {
                        if (has(now, d)) {
                            if (a.use >= 0) {
                                join(a.use, d);
                            }
                            a.use = d;
                        }
                    }
                    if (a.use < 0) {
                        unsupported("it reads a variable that was never set");
                    }
                    if (is_load(x.op)) {
                        same_debug(a.use, a.debug);
                    }
                }
                if (a.def >= 0) {
                    for (const int o : defs[x.a]) {
                        clear(now, o);
                    }
                    set(now, a.def);
                    if (x.op == IINC) {
                        join(a.def, a.use);
                    }
                    same_debug(a.def, a.debug);
                }
            }
        }
        for (const auto& known : by_debug) {
            debug_of_[root(known.second)] = known.first;
        }
    }

    V variable(int def, const std::string& type) {
        const int r = root(def);
        V& v = vars_[r];
        if (!v) {
            v = std::make_shared<Var>();
            v->type = type;
            if (const auto d = debug_of_.find(r); d != debug_of_.end()) {
                const Debug& info = code_.debug[z(d->second)];
                v->name = info.name;
                v->type = info.desc;
                v->signature = info.signature;
                v->synthetic = false;
                v->slot = info.slot;
            }
        }
        return v;
    }

    V temporary(const std::string& type) {
        auto v = std::make_shared<Var>();
        v->type = type.empty() ? "Ljava/lang/Object;" : type;
        extra_.push_back(v);
        return v;
    }

    /// What is stored in a variable can read it (i = i + 1): the two would keep each other alive.
    void forget_stores() {
        for (const auto& known : vars_) {
            known.second->stores.clear();
        }
        for (const V& v : extra_) {
            v->stores.clear();
        }
    }

    void reset() {
        forget_stores();
        vars_.clear();
        extra_.clear();
        params_.clear();
        caught_.clear();
        switch_of_.clear();
        int d = 0;
        if ((m_.access & AccStatic) == 0) {
            has_this_ = true;
            ++d;
        }
        for (const std::string& type : param_types_) {
            V v = variable(d++, type);
            v->type = type;
            v->parameter = true;
            params_.push_back(v);
        }
    }

    /// Types of variables the class file has no names for, from what is stored in them.
    void settle_types() {
        std::vector<V> all = extra_;
        for (const auto& known : vars_) {
            all.push_back(known.second);
        }
        for (int round = 0; round < 3; ++round) {
            for (const V& v : all) {
                if (!v->synthetic || v->parameter || v->stores.empty()) {
                    continue;
                }
                std::set<std::string> types;
                bool bits = true, some_boolean = false;
                for (const E& e : v->stores) {
                    if (is_boolean(*e)) {
                        some_boolean = true;
                        types.insert("Z");
                    } else if (e->kind != X::Null) {
                        bits = bits && is_bit(e);
                        if (!is_bit(e)) {
                            types.insert(type_of(e));
                        }
                    }
                }
                if (bits && !types.empty() && *types.begin() != "Z") {
                    continue;
                }
                if (bits && v->type.size() == 1 && v->type != "J" && (some_boolean || v->bool_use)) {
                    v->type = "Z";
                } else if (types.size() == 1) {
                    v->type = *types.begin();
                } else if (types.size() > 1) {
                    const bool small =
                        std::all_of(types.begin(), types.end(), [](const std::string& t) { return t.size() == 1; });
                    v->type = small ? "I" : "Ljava/lang/Object;";
                }
            }
        }
    }

    // ---- the graph ----

    int innermost(std::size_t block, std::size_t from = 0) const {
        for (std::size_t r = from; r < regions_.size(); ++r) {
            if (regions_[r].blocks[block]) {
                return static_cast<int>(r);
            }
        }
        return -1;
    }

    Node& node(int i) { return nodes_[z(i)]; }

    static bool leaves(const Region& r, const std::vector<int>& left) {
        return std::find(left.begin(), left.end(), r.id) != left.end();
    }

    void build_nodes() {
        nodes_.clear();
        const std::size_t n = blocks_.size();
        nodes_.resize(n + regions_.size());
        for (std::size_t k = 0; k < n; ++k) {
            nodes_[k].block = static_cast<int>(k);
            nodes_[k].pc = ins(blocks_[k].first).pc;
            nodes_[k].inner = innermost(k);
        }
        // the regions entered at each block, outermost first (they are sorted by size)
        std::map<int, std::vector<int>> enters;
        for (std::size_t r = regions_.size(); r-- > 0;) {
            const auto start = std::find(regions_[r].blocks.begin(), regions_[r].blocks.end(), true);
            enters[static_cast<int>(start - regions_[r].blocks.begin())].push_back(static_cast<int>(r));
        }
        // the node a jump from block `from` (-1: the method's start) to block `to` arrives at
        const std::vector<int> none;
        const auto enter = [&](int from, int to, const std::vector<int>& left) {
            if (const auto it = enters.find(to); it != enters.end()) {
                for (const int r : it->second) {
                    if (from < 0 || !regions_[z(r)].blocks[z(from)] || leaves(regions_[z(r)], left)) {
                        return static_cast<int>(n) + r;
                    }
                }
            }
            return to;
        };
        for (std::size_t k = 0; k < n; ++k) {
            for (std::size_t s = 0; s < blocks_[k].succ.size(); ++s) {
                nodes_[k].succ.push_back(enter(static_cast<int>(k), blocks_[k].succ[s], blocks_[k].left[s]));
            }
        }
        for (const auto& [start, list] : enters) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                const std::size_t r = z(list[i]);
                const Region& region = regions_[r];
                Node& t = nodes_[n + r];
                t.kind = Node::Kind::Try;
                t.region = static_cast<int>(r);
                t.pc = nodes_[z(start)].pc;
                t.inner = innermost(z(start), r + 1);
                t.succ.push_back(i + 1 < list.size() ? static_cast<int>(n) + list[i + 1] : start);
                for (const auto& h : region.handlers) {
                    const int b = block_at(h.target);
                    if (region.blocks[z(b)]) {
                        unsupported("an exception handler guards itself");
                    }
                    t.succ.push_back(enter(start, b, none));
                }
                for (std::size_t k = 0; k < n; ++k) {
                    if (!region.blocks[k]) {
                        continue;
                    }
                    for (std::size_t s = 0; s < blocks_[k].succ.size(); ++s) {
                        if (!region.blocks[z(blocks_[k].succ[s])] || leaves(region, blocks_[k].left[s])) {
                            t.also.push_back(nodes_[k].succ[s]);
                        }
                    }
                }
            }
        }
        // the only way into a region is its start
        for (std::size_t k = 0; k < n; ++k) {
            if (!blocks_[k].reached) {
                continue;
            }
            for (const int s : blocks_[k].succ) {
                for (std::size_t r = 0; r < regions_.size(); ++r) {
                    if (regions_[r].blocks[z(s)] && !regions_[r].blocks[k] && nodes_[n + r].pc != nodes_[z(s)].pc) {
                        unsupported("a jump goes into the middle of a try");
                    }
                }
            }
        }
        entry_ = enter(-1, 0, none);
    }

    std::vector<int> reverse_postorder() {
        std::vector<int> out;
        std::vector<char> seen(nodes_.size(), 0);
        std::vector<std::pair<int, std::size_t>> stack;
        std::vector<std::vector<int>> next(nodes_.size());
        const auto open = [&](int x) {
            seen[z(x)] = 1;
            auto& s = next[z(x)];
            s = node(x).succ;
            s.insert(s.end(), node(x).also.begin(), node(x).also.end());
            // the furthest first: it then ends up last, as in the source
            std::sort(s.begin(), s.end(), [&](int a, int b) { return node(a).pc > node(b).pc; });
            stack.emplace_back(x, 0);
            budget_.spend(static_cast<std::int64_t>(s.size()) + 1);
        };
        open(entry_);
        while (!stack.empty()) {
            const int x = stack.back().first;
            const auto& s = next[z(x)];
            if (stack.back().second < s.size()) {
                const int t = s[stack.back().second++];
                if (seen[z(t)] == 0) {
                    open(t);
                }
            } else {
                out.push_back(x);
                stack.pop_back();
            }
        }
        std::reverse(out.begin(), out.end());
        return out;
    }

    void count_preds() {
        budget_.spend(static_cast<std::int64_t>(nodes_.size() / 8) + 1);
        preds_.assign(nodes_.size(), {});
        for (std::size_t k = 0; k < nodes_.size(); ++k) {
            if (!nodes_[k].gone) {
                for (const int s : nodes_[k].succ) {
                    preds_[z(s)].push_back(static_cast<int>(k));
                }
            }
        }
    }

    // ---- running the blocks on a stack of expressions ----

    void simulate() {
        const std::vector<int> order = reverse_postorder();
        for (Node& n : nodes_) {
            n.gone = true;
        }
        for (const int x : order) {
            node(x).gone = false;
        }
        count_preds();
        for (const int x : order) {
            if (node(x).gone) {
                continue;
            }
            if (node(x).kind == Node::Kind::Try) {
                for (const int p : preds_[z(x)]) {
                    if (node(p).done && !node(p).out.empty()) {
                        unsupported("a try starts in the middle of an expression");
                    }
                }
                node(x).done = true;
                node(x).term = Node::Term::Goto;
                continue;
            }
            stack_.clear();
            enter_stack(x);
            now_ = x;
            run_block(x);
            node(x).out = std::move(stack_);
            stack_.clear();
            node(x).done = true;
            reduce(x);
        }
    }

    void enter_stack(int x) {
        const std::vector<int> preds = preds_[z(x)];
        // an exception handler starts with what was caught
        for (const int p : preds) {
            if (node(p).kind != Node::Kind::Try || node(p).succ[0] == x) {
                continue;
            }
            const Region& r = regions_[z(node(p).region)];
            if (preds.size() != 1) {
                unsupported("an exception handler is shared");
            }
            if (r.finally) {
                return;
            }
            for (std::size_t h = 0; h < r.handlers.size(); ++h) {
                if (node(p).succ[h + 1] == x) {
                    const auto& types = r.handlers[h].types;
                    const V v = temporary(types.size() == 1 ? "L" + types[0] + ";" : "Ljava/lang/Throwable;");
                    caught_[{p, static_cast<int>(h)}] = v;
                    stack_.push_back(local(v));
                    return;
                }
            }
        }
        std::size_t depth = 0;
        bool first = true, late = false;
        for (const int p : preds) {
            if (!node(p).done) {
                late = true;
                continue;
            }
            if (!first && depth != node(p).out.size()) {
                unsupported("the stack differs between paths");
            }
            depth = node(p).out.size();
            first = false;
        }
        if (depth == 0) {
            return;
        }
        if (late) {
            unsupported("a loop starts in the middle of an expression");
        }
        if (preds.size() == 1) {
            const int p = preds[0];
            if (node(p).inner != node(x).inner) {  // computed inside the try: kept in a variable
                for (E& e : node(p).out) {
                    if (e->kind == X::New && !e->flag) {
                        unsupported("a try is in the middle of an expression");
                    }
                    if (!pure(e)) {
                        const V v = temporary(type_of(e));
                        store_at_end(p, v, e);
                        e = local(v);
                    }
                }
            }
            stack_ = node(p).out;
            return;
        }
        for (std::size_t i = 0; i < depth; ++i) {
            const E e = node(preds[0]).out[i];
            if (pure(e) && std::all_of(preds.begin(), preds.end(), [&](int p) { return node(p).out[i] == e; })) {
                stack_.push_back(e);
                continue;
            }
            std::string type;
            for (const int p : preds) {
                const E& o = node(p).out[i];
                if (o->kind == X::New && !o->flag) {
                    unsupported("an object's construction can't be followed");
                }
                type = type.empty() || type == "I" ? type_of(o) : type;
            }
            const V v = temporary(type);
            for (const int p : preds) {
                store_at_end(p, v, node(p).out[i]);
            }
            stack_.push_back(local(v));
        }
    }

    void store_at_end(int p, const V& v, const E& e) {
        v->stores.push_back(e);
        node(p).stmts.emplace_back(S::Expr, expr(X::Assign, v->type, {local(v), e}));
    }

    void push(E e, int pc) {
        if (e->pc < 0) {
            e->pc = pc;
        }
        if (materialize_.count(pc) != 0 && !pure(e)) {
            e = keep(e);
        }
        stack_.push_back(std::move(e));
        if (stack_.size() > 2000) {
            unsupported("an expression is too long");
        }
    }

    /// Computes `e` now, into a variable; its value.
    E keep(const E& e) {
        const V v = temporary(type_of(e));
        v->stores.push_back(e);
        statement(expr(X::Assign, v->type, {local(v), e}));
        return local(v);
    }

    E pop() {
        if (stack_.empty()) {
            unsupported("the stack runs empty");
        }
        E e = std::move(stack_.back());
        stack_.pop_back();
        return e;
    }

    /// What is on the stack was computed before the statement that comes now: it goes into variables first when the
    /// statement could change it (always, for no statement).
    void settle_stack(const E& e) {
        std::vector<V> changed;
        if (e) {
            assigned(e, changed);
        }
        const bool quiet = e && ((e->kind == X::Assign && e->a[0]->kind == X::Local && pure(e->a[1])) ||
                                 (e->kind == X::Increment && e->a[0]->kind == X::Local));
        for (std::size_t i = 0; i < stack_.size(); ++i) {
            const E x = stack_[i];
            if (x->kind == X::New && !x->flag) {
                continue;
            }
            const bool stale = std::any_of(changed.begin(), changed.end(), [&](const V& v) { return reads(x, v); });
            if (!stale && (pure(x) || quiet)) {
                continue;
            }
            const V v = temporary(type_of(x));
            store_at_end(now_, v, x);
            const E l = local(v);
            std::replace(stack_.begin(), stack_.end(), x, l);
        }
    }

    void statement(const E& e, S kind = S::Expr) {
        settle_stack(e);
        node(now_).stmts.emplace_back(kind, e);
        budget_.spend();
    }

    /// Stores `v` in `place`; when the stack still holds the value ("a = b = c", "(x = f()) != null") the
    /// assignment is that value.
    void assign(const E& place, const E& v) {
        if (place->kind == X::Local && place->var->synthetic) {
            place->var->stores.push_back(v);
        }
        const bool kept = !stack_.empty() && stack_.back() == v && v->kind != X::Local && v->kind != X::Number && v->kind != X::Null &&
                          v->kind != X::String;
        E made;
        // x = (byte) (x + 1)
        E sum = v->kind == X::Cast && v->desc.size() == 1 ? v->a[0] : v;
        if (sum != v && sum->kind == X::Binary && !is_test(sum->op) && sum->a[0]->kind == X::Cast && sum->a[0]->flag &&
            type_of(place) == v->desc && same_place(sum->a[0]->a[0], place)) {  // i = (int) ((long) i + l)
            sum = binary(sum->op, sum->type, sum->a[0]->a[0], sum->a[1]);
        }
        if (sum->kind == X::Binary && !is_test(sum->op) && same_place(sum->a[0], place)) {
            const E old = sum->a[0];
            const E& by = sum->a[1];
            const bool one = (sum->op == "+" || sum->op == "-") && by->kind == X::Number &&
                             (by->type == "F" || by->type == "D" ? by->real == 1 : by->number == 1);
            const bool postfix = one && !stack_.empty() && stack_.back() == old;
            if (one) {
                made = expr(X::Increment, place->type, {place});
                made->op = sum->op == "+" ? "++" : "--";
                made->flag = kept;
            } else {
                made = expr(X::Assign, place->type, {place, by});
                made->op = sum->op;
            }
            made->pc = v->pc;
            if (postfix || kept) {
                stack_.back() = made;
                return;
            }
        } else {
            made = expr(X::Assign, place->type, {place, v});
            made->pc = v->pc;
            if (kept) {
                stack_.back() = made;
                return;
            }
        }
        statement(made);
    }

    static void note_boolean(const E& e, const std::string& wanted) {
        if (wanted == "Z" && e->kind == X::Local) {
            e->var->bool_use = true;
        }
    }

    std::vector<E> arguments(const std::string& desc) {
        const std::vector<std::string> types = parameters(desc);
        std::vector<E> out(types.size());
        for (std::size_t i = types.size(); i-- > 0;) {
            out[i] = pop();
            note_boolean(out[i], types[i]);
        }
        return out;
    }

    E constant(std::size_t index) {
        const Constant& k = c_.any(index);
        switch (k.tag) {
            case TagInteger:
                return number(k.number);
            case TagLong:
                return number(k.number, "J");
            case TagFloat:
            case TagDouble: {
                E e = number(0, k.tag == TagFloat ? "F" : "D");
                e->real = k.real;
                return e;
            }
            case TagString: {
                E e = expr(X::String, "Ljava/lang/String;");
                e->name = c_.utf8(k.a);
                return e;
            }
            case TagClass: {
                E e = expr(X::ClassLiteral, "Ljava/lang/Class;");
                const std::string& n = c_.utf8(k.a);
                e->desc = !n.empty() && n[0] == '[' ? n : "L" + n + ";";
                return e;
            }
            default:
                unsupported("it uses a constant Java source can't write");
        }
    }

    void run_block(int x) {
        const Block& b = blocks_[z(node(x).block)];
        node(x).term = b.succ.empty() ? Node::Term::None : Node::Term::Goto;
        for (int i = b.first; i <= b.last; ++i) {
            budget_.spend();
            const Ins& s = ins(i);
            if (s.end_finally) {
                node(x).ends_finally = true;
                return;
            }
            if (!s.nop) {
                step(i, s, x);
            }
        }
    }

    static std::string element(const E& array, const char* otherwise) {
        const std::string& t = type_of(array);
        return t.size() > 1 && t[0] == '[' ? t.substr(1) : otherwise;
    }

    void step(int i, const Ins& s, int x) {
        const int op = s.op;
        const int pc = s.pc;
        static const char* const kinds[] = {"I", "J", "F", "D", "Ljava/lang/Object;", "B", "C", "S"};
        if (op == 0 || op == GOTO) {
            return;
        }
        if (op == 1) {
            push(expr(X::Null, ""), pc);
        } else if (op <= 8) {
            push(number(op - 3), pc);
        } else if (op <= 10) {
            push(number(op - 9, "J"), pc);
        } else if (op <= 15) {
            E e = number(0, op <= 13 ? "F" : "D");
            e->real = op <= 13 ? op - 11 : op - 14;
            push(std::move(e), pc);
        } else if (op <= 17) {
            push(number(s.a), pc);
        } else if (op <= 20) {
            push(constant(z(s.a)), pc);
        } else if (is_load(op)) {
            const int def = access_[z(i)].use;
            if (has_this_ && root(def) == root(0)) {
                push(expr(X::This, "L" + c_.name + ";"), pc);
            } else {
                push(local(variable(def, kinds[op - ILOAD])), pc);
            }
        } else if (op >= 46 && op <= 53) {
            const E index = pop(), array = pop();
            push(expr(X::Index, element(array, kinds[op - 46]), {array, index}), pc);
        } else if (is_store(op)) {
            const E v = pop();
            const int def = access_[z(i)].def;
            if (has_this_ && root(def) == root(0)) {
                unsupported("it replaces `this`");
            }
            assign(local(variable(def, type_of(v).empty() ? kinds[op - ISTORE] : type_of(v))), v);
        } else if (op >= 79 && op <= 86) {
            const E v = pop(), index = pop(), array = pop();
            if (array->kind == X::NewArray && !array->held && v != array && !stack_.empty() && stack_.back() == array && array->a.size() == 1 &&
                array->a[0]->kind == X::Number && index->kind == X::Number && index->number >= array->number &&
                index->number < array->a[0]->number && index->number - array->number < 1000) {
                fill(array, index->number, v);  // new int[] {1, 2, 3}
                return;
            }
            assign(expr(X::Index, element(array, kinds[op - 79]), {array, index}), v);
        } else if (op == POP || op == 88) {
            const E v = pop();
            if (op == 88 && !wide(v)) {
                drop(pop());
            }
            drop(v);
        } else if (op >= 89 && op <= 95) {
            duplicate(op);
        } else if (op <= 115) {
            static const char* const names[] = {"+", "-", "*", "/", "%"};
            const E b = pop(), a = pop();
            push(binary(names[(op - 96) / 4], kinds[(op - 96) % 4], a, b), pc);
        } else if (op <= 119) {
            E e = expr(X::Unary, kinds[op - 116], {pop()});
            e->op = "-";
            push(std::move(e), pc);
        } else if (op <= 131) {
            static const char* const names[] = {"<<", ">>", ">>>", "&", "|", "^"};
            const E b = pop(), a = pop();
            const char* type = kinds[(op - 120) % 2];
            if (op >= 130 && is_int_const(b, -1)) {
                E e = expr(X::Unary, type, {a});
                e->op = "~";
                push(std::move(e), pc);
            } else {
                push(binary(names[(op - 120) / 2], type, a, b), pc);
            }
        } else if (op == IINC) {
            increment(i, s);
        } else if (op <= 147) {
            static const char* const to[] = {"J", "F", "D", "I", "F", "D", "I", "J", "D", "I", "J", "F", "B", "C", "S"};
            E e = expr(X::Cast, to[op - 133], {pop()});
            e->desc = to[op - 133];
            e->flag = op <= 135 || op == 137 || op == 138 || op == 141;  // widening: often needs no cast
            push(std::move(e), pc);
        } else if (op <= 152) {
            const E b = pop(), a = pop();
            E e = expr(X::Compare, "I", {a, b});
            e->flag = op == 150 || op == 152;
            push(std::move(e), pc);
        } else if (is_if(op)) {
            branch_on(s, x);
        } else if (is_switch(op)) {
            node(x).term = Node::Term::Switch;
            node(x).cond = pop();
        } else if (op >= IRETURN && op < RETURN) {
            const E v = pop();
            note_boolean(v, return_type(m_.desc));
            stack_.clear();
            statement(v, S::Return);
        } else if (op == RETURN) {
            stack_.clear();
            statement(nullptr, S::Return);
        } else if (op <= GETSTATIC + 3) {
            const Ref r = c_.ref(z(s.a));
            const bool put = op == GETSTATIC + 1 || op == GETSTATIC + 3;
            const bool on_object = op >= GETSTATIC + 2;
            const E v = put ? pop() : nullptr;
            std::vector<E> object;
            if (on_object) {
                object.push_back(pop());
            }
            const E e = expr(X::Field, r.desc, std::move(object));
            e->owner = r.owner;
            e->name = r.name;
            e->flag = !on_object;
            if (put) {
                note_boolean(v, r.desc);
                assign(e, v);
            } else {
                push(e, pc);
            }
        } else if (op <= INVOKEINTERFACE) {
            call(s);
        } else if (op == INVOKEDYNAMIC) {
            dynamic(s);
        } else if (op == NEW) {
            const std::string& n = c_.class_name(z(s.a));
            E e = expr(X::New, "L" + n + ";");
            e->owner = n;
            e->pc = pc;
            stack_.push_back(std::move(e));
        } else if (op == 188 || op == 189 || op == 197) {
            new_array(s);
        } else if (op == 190) {
            push(expr(X::Length, "I", {pop()}), pc);
        } else if (op == ATHROW) {
            const E v = pop();
            stack_.clear();
            statement(v, S::Throw);
        } else if (op == 192 || op == 193) {
            const std::string& n = c_.class_name(z(s.a));
            const std::string type = !n.empty() && n[0] == '[' ? n : "L" + n + ";";
            const E v = pop();
            if (op == 192 && type_of(v) == type) {
                stack_.push_back(v);
                return;
            }
            E e = expr(op == 192 ? X::Cast : X::InstanceOf, op == 192 ? type : "Z", {v});
            e->desc = type;
            push(std::move(e), pc);
        } else if (op == MONITORENTER) {
            statement(pop(), S::Lock);
        } else {
            unsupported("it leaves a lock in a way Java source can't");
        }
    }

    void drop(const E& v) {
        if (!pure(v) && std::find(stack_.begin(), stack_.end(), v) == stack_.end()) {
            statement(v);
        }
    }

    /// The values of an array written in place are kept as statements in its `body`; `number` counts them.
    static void fill(const E& array, std::int64_t index, const E& value) {
        if (!array->body) {
            array->body = std::make_shared<List>();
        }
        for (; array->number < index; ++array->number) {  // one the compiler left out is the type's zero
            array->body->emplace_back(S::Expr, array->type.size() == 2 ? number(0) : expr(X::Null, ""));
        }
        hold(*array, value);
        array->body->emplace_back(S::Expr, value);
        ++array->number;
    }

    void duplicate(int op) {
        // a value without a place of its own (a ?: made of several blocks) is computed first
        const auto prepare = [&](std::size_t from_top) {
            if (stack_.size() < from_top) {
                unsupported("the stack runs empty");
            }
            const E e = stack_[stack_.size() - from_top];
            if (e->pc < 0 && !pure(e)) {
                settle_stack(nullptr);
            }
        };
        prepare(1);
        if (op == 95) {  // swap
            prepare(2);
            if (!pure(stack_[stack_.size() - 1]) && !pure(stack_[stack_.size() - 2])) {
                settle_stack(nullptr);
            }
            std::swap(stack_[stack_.size() - 1], stack_[stack_.size() - 2]);
            return;
        }
        const bool two = op >= 92 && !wide(stack_.back());
        if (two) {
            prepare(2);
        }
        std::vector<E> top;
        for (int k = two ? 2 : 1; k > 0; --k) {
            top.insert(top.begin(), pop());
        }
        // how far down the copy goes: _x1 below one value, _x2 below two (or one long or double)
        int below = op == 90 || op == 93 ? 1 : op == 91 || op == 94 ? 2 : 0;
        std::vector<E> under;
        while (below > 0) {
            E e = pop();
            below -= wide(e) ? 2 : 1;
            under.insert(under.begin(), std::move(e));
        }
        stack_.insert(stack_.end(), top.begin(), top.end());
        stack_.insert(stack_.end(), under.begin(), under.end());
        if (op != 89 && op != 92) {
            stack_.insert(stack_.end(), top.begin(), top.end());
        } else {
            stack_.insert(stack_.end(), top.begin(), top.end());
        }
    }

    void increment(int i, const Ins& s) {
        const V v = variable(access_[z(i)].def, "I");
        E e;
        if (s.b == 1 || s.b == -1) {
            e = expr(X::Increment, "I", {local(v)});
            e->op = s.b == 1 ? "++" : "--";
            if (!stack_.empty() && is_local(stack_.back(), v) &&
                std::count_if(stack_.begin(), stack_.end(), [&](const E& x) { return reads(x, v); }) == 1) {
                e->pc = s.pc;
                stack_.back() = e;  // i++ as a value
                return;
            }
        } else {
            e = expr(X::Assign, "I", {local(v), number(s.b < 0 ? -std::int64_t{s.b} : s.b)});
            e->op = s.b < 0 ? "-" : "+";
        }
        statement(e);
    }

    void branch_on(const Ins& s, int x) {
        static const char* const ops[] = {"==", "!=", "<", ">=", ">", "<="};
        E cond;
        if (s.op == IFNULL || s.op == IFNONNULL) {
            cond = binary(s.op == IFNULL ? "==" : "!=", "Z", pop(), expr(X::Null, ""));
        } else if (s.op >= ICMPEQ) {
            const E b = pop(), a = pop();
            cond = binary(ops[s.op == ACMPEQ ? 0 : s.op == ACMPNE ? 1 : s.op - ICMPEQ], "Z", a, b);
        } else {
            const E v = pop();
            const std::string op = ops[s.op - IFEQ];
            if (v->kind == X::Compare) {
                // on NaN the compare gives 1 (..g) or -1 (..l): when the jump is taken then, it is "not the opposite"
                const bool nan_taken = v->flag ? op == ">" || op == ">=" : op == "<" || op == "<=";
                if (type_of(v->a[0]) != "J" && nan_taken) {
                    cond = expr(X::Unary, "Z", {binary(flipped(op), "Z", v->a[0], v->a[1])});
                    cond->op = "!";
                } else {
                    cond = binary(op, "Z", v->a[0], v->a[1]);
                }
            } else {
                if (s.op == IFEQ || s.op == IFNE) {
                    note_boolean(v, "Z");
                }
                cond = binary(op, "Z", v, number(0));  // could be a boolean's test: settled when printed
            }
        }
        std::vector<V> changed;
        assigned(cond, changed);
        for (const E& e : stack_) {
            if (std::any_of(changed.begin(), changed.end(), [&](const V& v) { return reads(e, v); })) {
                unsupported("an expression changes a variable it read before");
            }
        }
        if (spill_.count(node(x).block) != 0) {
            settle_stack(nullptr);
        }
        if (node(x).succ[0] == node(x).succ[1]) {  // both ways lead to the same place
            node(x).succ.pop_back();
            node(x).term = Node::Term::Goto;
            count_preds();
            if (!pure(cond)) {
                (void)keep(cond);
            }
            return;
        }
        node(x).cond = cond;
        node(x).term = Node::Term::If;
    }

    void call(const Ins& s) {
        const Ref r = c_.ref(z(s.a));
        std::vector<E> args = arguments(r.desc);
        const std::string type = return_type(r.desc);
        if (r.name == "<init>") {
            const E object = pop();
            if (object->kind == X::New && !object->flag) {
                construct(object, r, std::move(args), s.pc);
                return;
            }
            if (object->kind != X::This) {
                unsupported("an object's construction can't be followed");
            }
            args.insert(args.begin(), object);
        } else if (s.op != INVOKESTATIC) {
            args.insert(args.begin(), pop());
        }
        E e = expr(X::Call, type, std::move(args));
        e->owner = r.owner;
        e->name = r.name;
        e->desc = r.desc;
        e->flag = s.op == INVOKESTATIC;
        e->special = s.op == INVOKESPECIAL;
        if (type == "V") {
            e->pc = s.pc;
            statement(e);
            return;
        }
        // new StringBuilder().append(a).append(b).toString(): what older compilers make of a + b
        if (r.owner == "java/lang/StringBuilder" && r.name == "toString") {
            if (E joined = concatenation(e)) {
                e = std::move(joined);
            }
        }
        push(std::move(e), s.pc);
    }

    void construct(const E& object, const Ref& r, std::vector<E> args, int pc) {
        for (const E& a : args) {
            if (a == object) {
                unsupported("an object's construction can't be followed");
            }
        }
        object->flag = true;
        object->desc = r.desc;
        object->pc = pc;
        for (const E& a : args) {
            hold(*object, a);
        }
        object->a = std::move(args);
        if (std::find(stack_.begin(), stack_.end(), object) == stack_.end()) {
            statement(object);
        } else if (materialize_.count(pc) != 0) {
            settle_stack(nullptr);
        }
    }

    static E concatenation(const E& e) {
        std::vector<E> parts;
        E at = e->a[0];
        while (at->kind == X::Call && at->name == "append" && at->owner == "java/lang/StringBuilder" &&
               at->a.size() == 2) {
            E part = at->a[1];
            const std::string type = parameters(at->desc)[0];
            if (type == "[C" || type == "Ljava/lang/CharSequence;") {
                return nullptr;
            }
            if (part->kind == X::Number && (type == "C" || type == "Z")) {
                part = number(part->number, type);
            }
            parts.insert(parts.begin(), part);
            at = E(at->a[0]);
        }
        if (at->kind != X::New || !at->flag || at->a.size() > 1) {
            return nullptr;
        }
        if (at->a.size() == 1) {
            if (at->desc != "(Ljava/lang/String;)V") {
                return nullptr;
            }
            parts.insert(parts.begin(), at->a[0]);
        }
        return parts.size() < 2 ? nullptr : expr(X::Concat, "Ljava/lang/String;", std::move(parts));
    }

    struct Bootstrap {
        Ref method;
        std::vector<std::size_t> arguments;
    };

    Bootstrap bootstrap(std::size_t wanted) const {
        const Attribute* a = find(c_.attributes, "BootstrapMethods");
        if (a == nullptr) {
            throw BadClass("the bootstrap methods are missing");
        }
        Reader in(a->data);
        const std::size_t n = in.u2();
        for (std::size_t i = 0; i < n; ++i) {
            budget_.spend();
            const std::size_t handle = in.u2();
            std::vector<std::size_t> arguments;
            for (int k = in.u2(); k > 0; --k) {
                arguments.push_back(in.u2());
            }
            if (i == wanted) {
                return {c_.ref(c_.at(handle, TagMethodHandle).b), std::move(arguments)};
            }
        }
        throw BadClass("a bootstrap method is missing");
    }

    void dynamic(const Ins& s) {
        const Constant& k = c_.at(z(s.a), TagInvokeDynamic);
        const Ref site = c_.name_and_type(k.b);
        const Bootstrap b = bootstrap(k.a);
        std::vector<E> args = arguments(site.desc);
        const std::string type = return_type(site.desc);
        if (b.method.owner == "java/lang/invoke/StringConcatFactory") {
            push(string_factory(b, site, args), s.pc);
            return;
        }
        if (b.method.owner == "java/lang/invoke/LambdaMetafactory" && b.arguments.size() >= 3) {
            push(lambda(b, args, type), s.pc);
            return;
        }
        // anything else (pattern switches, records' own methods, other languages): written as the call it is
        E e = expr(X::Call, type, std::move(args));
        e->owner = b.method.owner;
        e->name = b.method.owner == "java/lang/runtime/SwitchBootstraps" ? b.method.name : site.name;
        e->desc = site.desc;
        e->flag = true;
        push(std::move(e), s.pc);
    }

    E string_factory(const Bootstrap& b, const Ref& site, const std::vector<E>& args) {
        const std::vector<std::string> types = parameters(site.desc);
        std::vector<E> parts;
        std::size_t next = 0;
        const auto argument = [&] {
            if (next >= args.size()) {
                throw BadClass("a string's parts are damaged");
            }
            E e = args[next];
            if (e->kind == X::Number && (types[next] == "C" || types[next] == "Z")) {
                e = number(e->number, types[next]);
            }
            ++next;
            parts.push_back(std::move(e));
        };
        if (b.arguments.empty()) {
            while (next < args.size()) {
                argument();
            }
        } else {
            const std::string recipe = c_.utf8(c_.at(b.arguments[0], TagString).a);
            std::size_t constant_at = 1;
            std::string text;
            const auto flush = [&] {
                if (!text.empty()) {
                    E e = expr(X::String, "Ljava/lang/String;");
                    e->name = std::exchange(text, {});
                    parts.push_back(std::move(e));
                }
            };
            for (const char ch : recipe) {
                if (ch == 1) {
                    flush();
                    argument();
                } else if (ch == 2) {
                    flush();
                    if (constant_at >= b.arguments.size()) {
                        throw BadClass("a string's parts are damaged");
                    }
                    parts.push_back(constant(b.arguments[constant_at++]));
                } else {
                    text += ch;
                }
            }
            flush();
        }
        if (parts.empty()) {
            parts.push_back(expr(X::String, "Ljava/lang/String;"));
        }
        return expr(X::Concat, "Ljava/lang/String;", std::move(parts));
    }

    E lambda(const Bootstrap& b, const std::vector<E>& args, const std::string& type) {
        const Constant& handle = c_.at(b.arguments[1], TagMethodHandle);
        const Ref target = c_.ref(handle.b);
        const int kind = handle.a;  // 6: static, 8: constructor, others: on an object
        const Member* own = nullptr;
        for (const Member& m : c_.methods) {
            if (target.owner == c_.name && m.name == target.name && m.desc == target.desc &&
                (m.access & AccSynthetic) != 0) {
                own = &m;
            }
        }
        const std::string id = target.name + target.desc;
        if (own != nullptr && budget_.lambdas.size() < 8 &&
            std::find(budget_.lambdas.begin(), budget_.lambdas.end(), id) == budget_.lambdas.end()) {
            const Deeper deeper(budget_);
            budget_.lambdas.push_back(id);
            Method m;
            try {
                m = decompile_method(c_, *own, budget_);
            } catch (...) {
                budget_.lambdas.pop_back();
                throw;
            }
            budget_.lambdas.pop_back();
            const std::size_t instance = (own->access & AccStatic) == 0 ? 1 : 0;
            if (args.size() < instance || args.size() - instance > m.params.size()) {
                throw BadClass("a lambda is damaged");
            }
            E e = expr(X::Lambda, type, args);
            e->name = target.name;
            e->desc = target.desc;
            for (std::size_t i = 0; i < m.params.size(); ++i) {
                if (i + instance < args.size()) {
                    m.params[i]->alias = args[i + instance];
                } else {
                    e->params.push_back(m.params[i]);
                }
            }
            e->body = std::make_shared<List>(std::move(m.body));
            return e;
        }
        if (args.size() > 1) {
            unsupported("a lambda's code can't be followed");
        }
        E e = expr(X::MethodRef, type, args);
        e->owner = target.owner;
        e->name = kind == 8 ? "new" : target.name;
        e->flag = kind == 6 || kind == 8;
        return e;
    }

    void new_array(const Ins& s) {
        static const char* const prims[] = {"[Z", "[C", "[F", "[D", "[B", "[S", "[I", "[J"};
        std::string type;
        if (s.op == 188) {
            if (s.a < 4 || s.a > 11) {
                throw BadClass("an array's type is damaged");
            }
            type = prims[s.a - 4];
        } else {
            const std::string& n = c_.class_name(z(s.a));
            type = s.op == 197 ? n : !n.empty() && n[0] == '[' ? "[" + n : "[L" + n + ";";
        }
        std::vector<E> sizes;
        for (int k = s.op == 197 ? s.b : 1; k > 0; --k) {
            sizes.insert(sizes.begin(), pop());
        }
        if (sizes.empty() || type.find_first_not_of('[') < sizes.size()) {
            throw BadClass("an array's type is damaged");
        }
        push(expr(X::NewArray, type, std::move(sizes)), s.pc);
    }

    // ---- folding conditions: a && b, a || b, a ? b : c ----

    void remove(int x) {
        node(x).gone = true;
        node(x).succ.clear();
        node(x).out.clear();
    }

    /// Whether `o`, the other way out of `p`, holds nothing but its end `term`, on the same stack.
    bool sibling(int o, int x, int p, Node::Term term) {
        const Node& n = node(o);
        return o != x && n.kind == Node::Kind::Block && n.done && !n.gone && n.term == term && n.stmts.empty() &&
               preds_[z(o)].size() == 1 && n.inner == node(p).inner;
    }

    void reduce(int x) {
        using T = Node::Term;
        for (;;) {
            budget_.spend();
            if (preds_[z(x)].size() != 1 || x == entry_) {
                return;
            }
            const int p = preds_[z(x)][0];
            Node& a = node(p);
            Node& b = node(x);
            if (a.kind != Node::Kind::Block || !a.done || a.inner != b.inner || p == x) {
                return;
            }
            if (a.term == T::Goto) {  // one after the other
                std::move(b.stmts.begin(), b.stmts.end(), std::back_inserter(a.stmts));
                b.stmts.clear();
                a.term = b.term;
                a.cond = b.cond;
                a.out = b.out;
                a.ends_finally = b.ends_finally;
                a.succ = b.succ;
                switch_of_[p] = last_block(x);
                remove(x);
                for (const int s : a.succ) {
                    std::replace(preds_[z(s)].begin(), preds_[z(s)].end(), x, p);
                }
                x = p;
                continue;
            }
            if (a.term != T::If || !b.stmts.empty() || b.ends_finally) {
                return;
            }
            const int yes = a.succ[0], no = a.succ[1];
            const int o = x == yes ? no : yes;
            if (b.term == T::If && b.out == a.out) {
                const int by = b.succ[0], bn = b.succ[1];
                if (x == no && by == yes) {
                    a.cond = binary("||", "Z", a.cond, b.cond);
                    a.succ = {yes, bn};
                } else if (x == no && bn == yes) {
                    a.cond = binary("&&", "Z", make_not(a.cond), b.cond);
                    a.succ = {by, yes};
                } else if (x == yes && bn == no) {
                    a.cond = binary("&&", "Z", a.cond, b.cond);
                    a.succ = {by, no};
                } else if (x == yes && by == no) {
                    a.cond = binary("&&", "Z", a.cond, make_not(b.cond));
                    a.succ = {bn, no};
                } else {  // a ? b : c as a condition
                    if (!sibling(o, x, p, T::If) || node(o).out != a.out) {
                        return;
                    }
                    E c = node(o).cond;
                    if (node(o).succ[0] == bn && node(o).succ[1] == by) {
                        c = make_not(c);
                    } else if (node(o).succ[0] != by || node(o).succ[1] != bn) {
                        return;
                    }
                    a.cond = expr(X::Ternary, "Z", {make_not(a.cond), x == yes ? c : b.cond, x == yes ? b.cond : c});
                    a.succ = {by, bn};
                    remove(o);
                }
            } else if (b.term == T::Goto && b.out.size() == a.out.size() + 1) {
                if (!sibling(o, x, p, T::Goto) || node(o).succ != b.succ || node(o).out.size() != b.out.size() ||
                    !std::equal(a.out.begin(), a.out.end(), b.out.begin()) ||
                    !std::equal(a.out.begin(), a.out.end(), node(o).out.begin())) {
                    return;
                }
                const E t = node(yes).out.back(), f = node(no).out.back();
                if ((t->kind == X::New && !t->flag) || (f->kind == X::New && !f->flag)) {
                    return;
                }
                const bool plain = t->kind == X::Null || t->kind == X::Number;
                E value = expr(X::Ternary, plain && !type_of(f).empty() ? type_of(f) : type_of(t), {make_not(a.cond), f, t});
                a.succ = b.succ;
                a.term = T::Goto;
                a.cond = nullptr;
                a.out.push_back(std::move(value));
                remove(o);
            } else {
                return;
            }
            remove(x);
            count_preds();
            x = p;
        }
    }

    /// The last of the blocks joined into the node: the one with its switch.
    int last_block(int x) const {
        const auto it = switch_of_.find(x);
        return it != switch_of_.end() ? it->second : nodes_[z(x)].block;
    }

    /// An expression that ended up in two places would be computed twice: it is kept in a variable on the next try.
    bool find_twice() {
        std::map<const Expr*, int> seen;
        bool twice = false, again = false;
        const auto look = [&](const E& e) {
            budget_.spend();
            if (++seen[e.get()] == 2 && !pure(e)) {
                twice = true;
                again = (e->pc >= 0 && materialize_.insert(e->pc).second) || again;
            }
        };
        for (const Node& n : nodes_) {
            if (!n.gone) {
                each_expr(n.stmts, look);
                each_expr(n.cond, look);
            }
        }
        if (twice && !again) {
            // that didn't help: what stays on the stack where a condition splits the way is kept there
            for (const Node& n : nodes_) {
                if (!n.gone && n.block >= 0 && n.term == Node::Term::If && !n.out.empty()) {
                    again = spill_.insert(last_block(static_cast<int>(&n - nodes_.data()))).second || again;
                }
            }
            if (!again) {
                unsupported("a value is used twice");
            }
        }
        return again;
    }

    // ---- order: dominators, loops ----

    void dominators() {
        rpo_ = reverse_postorder();
        number_.assign(nodes_.size(), -1);
        for (std::size_t i = 0; i < rpo_.size(); ++i) {
            number_[z(rpo_[i])] = static_cast<int>(i);
        }
        preds_.assign(nodes_.size(), {});
        for (const int x : rpo_) {
            for (const auto* list : {&node(x).succ, &node(x).also}) {
                for (const int s : *list) {
                    preds_[z(s)].push_back(x);
                }
            }
        }
        idom_.assign(nodes_.size(), -1);
        idom_[z(entry_)] = entry_;
        for (bool changed = true; changed;) {
            changed = false;
            for (const int x : rpo_) {
                if (x == entry_) {
                    continue;
                }
                int d = -1;
                for (int p : preds_[z(x)]) {
                    budget_.spend();
                    if (idom_[z(p)] < 0) {
                        continue;
                    }
                    if (d < 0) {
                        d = p;
                    }
                    while (d != p) {
                        budget_.spend();
                        if (number_[z(p)] > number_[z(d)]) {
                            p = idom_[z(p)];
                        } else {
                            d = idom_[z(d)];
                        }
                    }
                }
                if (d != idom_[z(x)]) {
                    idom_[z(x)] = d;
                    changed = true;
                }
            }
        }
    }

    bool dominates(int a, int b) {
        const int n = number_[z(a)];
        while (number_[z(b)] > n) {
            budget_.spend();
            b = idom_[z(b)];
        }
        return a == b;
    }

    int end_pc(int x) { return node(x).block >= 0 ? ins(blocks_[z(last_block(x))].last).pc : node(x).pc; }

    void order() {
        for (Node& n : nodes_) {
            std::erase_if(n.also, [&](int t) { return node(t).gone; });
        }
        dominators();
        std::map<int, std::set<int>> loops;  // header -> its nodes
        for (const int x : rpo_) {
            for (const int s : node(x).succ) {
                if (number_[z(s)] > number_[z(x)]) {
                    continue;
                }
                if (!dominates(s, x)) {
                    unsupported("its jumps can't be written as loops");
                }
                std::set<int>& body = loops[s];
                body.insert(s);
                std::vector<int> todo{x};
                while (!todo.empty()) {
                    const int t = todo.back();
                    todo.pop_back();
                    budget_.spend();
                    if (body.insert(t).second) {
                        for (const int p : preds_[z(t)]) {
                            const auto& real = node(p).succ;
                            if (std::find(real.begin(), real.end(), t) != real.end()) {
                                todo.push_back(p);
                            }
                        }
                    }
                }
            }
        }
        // what comes after a loop in the code goes after it in the text: a node before the loop leads to both
        std::map<int, std::vector<int>> exits;
        for (const auto& [header, body] : loops) {
            exits[header] = loop_exits(header, body);
        }
        std::map<int, int> before;
        for (const auto& [header, body] : loops) {
            const int p = static_cast<int>(nodes_.size());
            Node n;
            n.kind = Node::Kind::Loop;
            n.pc = node(header).pc;
            n.inner = node(header).inner;
            n.term = Node::Term::Goto;
            n.succ = {header};
            for (const int e : exits[header]) {
                const auto it = before.find(e);
                n.also.push_back(it != before.end() ? it->second : e);
            }
            for (int x = 0; x < p; ++x) {
                if (!node(x).gone && body.count(x) == 0 && !(node(x).kind == Node::Kind::Loop && inside(x, body))) {
                    std::replace(node(x).succ.begin(), node(x).succ.end(), header, p);
                    std::replace(node(x).also.begin(), node(x).also.end(), header, p);
                }
            }
            nodes_.push_back(std::move(n));
            before[header] = p;
            if (entry_ == header) {
                entry_ = p;
            }
        }
        dominators();
        header_.assign(nodes_.size(), false);
        merge_.assign(nodes_.size(), false);
        children_.assign(nodes_.size(), {});
        falls_.assign(nodes_.size(), false);
        for (const int x : rpo_) {
            int forward = 0;
            for (const int p : preds_[z(x)]) {
                if (number_[z(p)] < number_[z(x)]) {
                    ++forward;
                } else if (dominates(x, p)) {
                    header_[z(x)] = true;
                } else {
                    unsupported("its jumps can't be written as loops");
                }
            }
            merge_[z(x)] = forward > 1;
            if (x != entry_) {
                children_[z(idom_[z(x)])].push_back(x);
            }
        }
    }

    /// Whether the loop entered at node `x` (made for it) lies in `body`.
    bool inside(int x, const std::set<int>& body) { return body.count(node(x).succ[0]) != 0; }

    std::vector<int> loop_exits(int header, const std::set<int>& body) {
        int last = 0;
        for (const int x : body) {
            last = std::max(last, end_pc(x));
        }
        std::vector<int> exits;
        std::set<int> seen(body);
        std::vector<int> todo(body.begin(), body.end());
        while (!todo.empty()) {
            const int x = todo.back();
            todo.pop_back();
            for (const int s : node(x).succ) {
                budget_.spend();
                if (number_[z(s)] <= number_[z(header)] || !seen.insert(s).second) {
                    continue;
                }
                // a handler belongs to its try, wherever its code stands
                const bool handler = node(x).kind == Node::Kind::Try && s != node(x).succ[0];
                if ((node(s).pc > last && !handler) || !dominates(header, s)) {
                    exits.push_back(s);
                } else {
                    todo.push_back(s);
                }
            }
        }
        return exits;
    }

    // ---- the graph as nested statements ----

    static Stmt jump(int to, bool cont) {
        Stmt s;
        s.kind = S::Jump;
        s.node = to;
        s.cont = cont;
        return s;
    }

    /// From `from` to `to`: -1 when a statement did it (a break or continue), else the node to go on with here.
    int go(int from, int to, List& out) {
        const bool back = number_[z(to)] <= number_[z(from)];
        if (back || merge_[z(to)]) {
            out.push_back(jump(to, back));
            return -1;
        }
        return to;
    }

    void branch(int from, int to, List& out, int depth) {
        if (const int t = go(from, to, out); t >= 0) {
            tree(t, out, depth + 1);
        }
    }

    void tree(int x, List& out, int depth) {
        const Deeper deeper(budget_);
        if (depth > 90) {
            unsupported("it is nested too deeply");
        }
        while (x >= 0) {
            budget_.spend();
            if (header_[z(x)]) {
                Stmt loop;
                loop.kind = S::Loop;
                loop.node = x;
                if (const int t = wrapped(x, loop.body, depth + 1); t >= 0) {
                    tree(t, loop.body, depth + 1);
                }
                out.push_back(std::move(loop));
                return;
            }
            x = wrapped(x, out, depth);
        }
    }

    /// The node, and after it the nodes several paths from it lead to. Returns what to go on with, or -1.
    int wrapped(int x, List& out, int depth) {
        mark_falls(x);
        std::vector<int> merges;
        for (const int k : children_[z(x)]) {
            if (merge_[z(k)] && !falls_[z(k)]) {
                merges.push_back(k);
            }
        }
        std::sort(merges.begin(), merges.end(), [&](int a, int b) { return number_[z(a)] < number_[z(b)]; });
        if (merges.empty()) {
            return within(x, out, depth);
        }
        if (merges.size() > 60) {
            unsupported("it is nested too deeply");
        }
        List inner;
        if (const int t = within(x, inner, depth + 1); t >= 0) {
            tree(t, inner, depth + 1);
        }
        for (std::size_t i = 0;; ++i) {
            Stmt b;
            b.kind = S::Block;
            b.node = merges[i];
            b.body = std::move(inner);
            if (i + 1 == merges.size()) {
                out.push_back(std::move(b));
                return merges[i];
            }
            inner = List();
            inner.push_back(std::move(b));
            tree(merges[i], inner, depth + 1);
        }
    }

    std::vector<int> case_targets(int x) {
        std::vector<int> t = node(x).succ;
        std::sort(t.begin(), t.end(), [&](int a, int b) { return std::pair(node(a).pc, a) < std::pair(node(b).pc, b); });
        t.erase(std::unique(t.begin(), t.end()), t.end());
        return t;
    }

    /// A case the one before it falls into is written after it, not as a place both jump to.
    void mark_falls(int x) {
        if (node(x).term != Node::Term::Switch) {
            return;
        }
        const std::vector<int> targets = case_targets(x);
        for (std::size_t i = 0; i < targets.size(); ++i) {
            const int t = targets[i];
            if (!merge_[z(t)] || idom_[z(t)] != x || number_[z(t)] <= number_[z(x)]) {
                continue;
            }
            // the switch itself can lead there more than once (several values)
            const auto& p = preds_[z(t)];
            const bool before = i > 0 && idom_[z(targets[i - 1])] == x &&
                                (!merge_[z(targets[i - 1])] || falls_[z(targets[i - 1])]);
            falls_[z(t)] = std::all_of(p.begin(), p.end(), [&](int q) {
                return q == x || number_[z(q)] >= number_[z(t)] || (before && dominates(targets[i - 1], q));
            });
        }
    }

    int within(int x, List& out, int depth) {
        Node& n = node(x);
        if (written_[z(x)]) {
            unsupported("part of it can't be placed");
        }
        written_[z(x)] = true;
        std::move(n.stmts.begin(), n.stmts.end(), std::back_inserter(out));
        n.stmts.clear();
        if (n.kind == Node::Kind::Try) {
            attempt(x, out, depth);
            return -1;
        }
        switch (n.term) {
            case Node::Term::None:
                if (n.ends_finally) {
                    out.push_back(jump(-2, false));
                }
                return -1;
            case Node::Term::Goto:
                return go(x, n.succ[0], out);
            case Node::Term::If: {
                // the compiler jumps over the "then" part when the condition is false
                Stmt s(S::If, make_not(n.cond));
                branch(x, n.succ[1], s.body, depth);
                out.push_back(std::move(s));
                return go(x, n.succ[0], out);
            }
            case Node::Term::Switch:
                break;
        }
        Stmt s(S::Switch, n.cond);
        const Ins& i = ins(blocks_[z(last_block(x))].last);
        for (const int t : case_targets(x)) {
            Case c;
            c.target = t;
            for (std::size_t k = 0; k < i.cases.size() && k < n.succ.size(); ++k) {
                if (n.succ[k] == t) {
                    c.values.push_back(i.cases[k].first);
                }
            }
            c.is_default = n.succ.back() == t;
            if (c.is_default) {
                c.values.clear();  // "case 1: default:" says no more than "default:"
            }
            c.here = falls_[z(t)] && idom_[z(t)] == x;
            if (c.here) {
                tree(t, c.body, depth + 1);
            } else {
                branch(x, t, c.body, depth);
            }
            s.cases.push_back(std::move(c));
        }
        out.push_back(std::move(s));
        return -1;
    }

    void attempt(int x, List& out, int depth) {
        const Region& r = regions_[z(node(x).region)];
        const std::vector<int> succ = node(x).succ;
        Stmt s;
        s.kind = S::Try;
        s.try_kind = r.kind;
        branch(x, succ[0], s.body, depth);
        for (std::size_t h = 0; h < r.handlers.size(); ++h) {
            List body;
            if (merge_[z(succ[h + 1])]) {
                unsupported("an exception handler is shared");
            }
            tree(succ[h + 1], body, depth + 1);
            if (r.finally) {
                s.other = std::move(body);
                s.has_finally = true;
                break;
            }
            Catch c;
            c.types = r.handlers[h].types;
            const auto it = caught_.find({x, static_cast<int>(h)});
            if (it == caught_.end()) {
                unsupported("an exception handler can't be followed");
            }
            c.var = it->second;
            c.body = std::move(body);
            s.catches.push_back(std::move(c));
        }
        out.push_back(std::move(s));
    }

    // ---- simplifying: jumps to where control goes anyway disappear, loops and else parts get their form ----
    // A "place" is a point in the text. Every jump goes to one; two jumps that arrive at the same point have the same
    // place, so a jump whose place is what comes next anyway can go.

    int place() { return ++fresh_; }
    int resolve(const Stmt& j) const {
        const auto& m = j.cont ? again_ : after_;
        const auto it = m.find(j.node);
        if (it == m.end()) {
            unsupported("a jump can't be followed");
        }
        return it->second;
    }

    template <class F>
    static bool any_jump(const List& list, const F& f) {
        return std::any_of(list.begin(), list.end(), [&](const Stmt& s) {
            return (s.kind == S::Jump && f(s)) || any_jump(s.body, f) || any_jump(s.other, f) ||
                   std::any_of(s.cases.begin(), s.cases.end(), [&](const Case& c) { return any_jump(c.body, f); }) ||
                   std::any_of(s.catches.begin(), s.catches.end(), [&](const Catch& c) { return any_jump(c.body, f); });
        });
    }
    bool jumps_to(const List& list, int to) {
        budget_.spend(static_cast<std::int64_t>(list.size()) + 1);
        return any_jump(list, [&](const Stmt& s) { return s.target == to; });
    }
    /// How many jumps start the loop of `header` again (before simplifying).
    int repeats(const List& list, int header) {
        int n = 0;
        any_jump(list, [&](const Stmt& s) {
            n += s.node == header && s.cont ? 1 : 0;
            budget_.spend();
            return false;
        });
        return n;
    }

    /// Whether control can go on after the list; true when in doubt.
    bool completes(const List& list) {
        if (list.empty()) {
            return true;
        }
        const Stmt& s = list.back();
        switch (s.kind) {
            case S::Return:
            case S::Throw:
            case S::Jump:
                return false;
            case S::If:
                return s.other.empty() || completes(s.body) || completes(s.other);
            case S::Block:
                return completes(s.body) || jumps_to(s.body, s.after);
            case S::Loop:
                return s.loop != Loop::Forever || jumps_to(s.body, s.after);
            case S::Try:
                return completes(s.body) ||
                       std::any_of(s.catches.begin(), s.catches.end(), [&](const Catch& c) { return completes(c.body); });
            default:
                return true;
        }
    }

    static void cut(List& l, std::size_t size) { l.erase(l.begin() + static_cast<std::ptrdiff_t>(size), l.end()); }
    static void take_out(List& l, std::size_t at, std::size_t n = 1) {
        const auto from = l.begin() + static_cast<std::ptrdiff_t>(at);
        l.erase(from, from + static_cast<std::ptrdiff_t>(n));
    }

    void simplify(List& l, int follow) {
        const Deeper deeper(budget_);
        for (std::size_t i = 0; i < l.size(); ++i) {
            budget_.spend();
            const int next = i + 1 == l.size() ? follow : l[i + 1].kind == S::Jump ? resolve(l[i + 1]) : place();
            Stmt& s = l[i];
            if (s.kind == S::Jump) {
                s.target = resolve(s);
                cut(l, s.target == follow ? i : i + 1);
                return;
            }
            if (s.kind == S::Return || s.kind == S::Throw) {
                cut(l, i + 1);
                return;
            }
            if (s.kind == S::Block) {
                s.after = after_[s.node] = next;
                simplify(s.body, next);
                if (!jumps_to(s.body, next)) {
                    List body = std::move(s.body);
                    const std::size_t n = body.size();
                    take_out(l, i);
                    l.insert(l.begin() + static_cast<std::ptrdiff_t>(i), std::make_move_iterator(body.begin()),
                             std::make_move_iterator(body.end()));
                    i += n;
                    --i;  // the loop's ++ (wraps round for an empty block at 0, as it should)
                }
            } else if (s.kind == S::If) {
                if (condition(l, i, follow)) {
                    return;
                }
            } else if (s.kind == S::Loop) {
                i = loop(l, i, next);
            } else if (s.kind == S::Switch) {
                cases(s, next);
            } else if (s.kind == S::Try) {
                simplify(s.body, next);
                for (Catch& c : s.catches) {
                    simplify(c.body, next);
                }
                if (s.has_finally) {
                    const int outer = std::exchange(after_[-2], place());
                    const int end = after_[-2];
                    simplify(s.other, end);
                    after_[-2] = outer;
                    wrap(s.other, end);
                }
            }
        }
    }

    /// An if: what follows it becomes its else part when that is where the "then" part's end doesn't go. True when
    /// the rest of the list was taken in.
    bool condition(List& l, std::size_t i, int follow) {
        const bool last = i + 1 == l.size();
        const bool room = budget_.depth < Budget::kMaxDepth / 3;
        simplify(l[i].body, last || room ? follow : place());
        if (last) {
            if (l[i].body.empty() && pure(l[i].e)) {
                take_out(l, i);
            }
            return true;
        }
        const bool empty = l[i].body.empty();
        if (!room || (!empty && !completes(l[i].body))) {
            return false;
        }
        List rest(std::make_move_iterator(l.begin() + static_cast<std::ptrdiff_t>(i) + 1), std::make_move_iterator(l.end()));
        cut(l, i + 1);
        simplify(rest, follow);
        if (!empty) {
            l[i].other = std::move(rest);
        } else if (rest.empty() && pure(l[i].e)) {
            take_out(l, i);
        } else {
            l[i].e = make_not(l[i].e);
            l[i].body = std::move(rest);
        }
        return true;
    }

    void wrap(List& body, int after) {
        if (jumps_to(body, after)) {
            Stmt b;
            b.kind = S::Block;
            b.after = after;
            b.body = std::move(body);
            body = List();
            body.push_back(std::move(b));
        }
    }

    bool only_jump(const List& l, int to) const {
        return l.size() == 1 && l[0].kind == S::Jump && resolve(l[0]) == to;
    }

    /// Returns the loop's index in the list (a statement before it can go into its head).
    std::size_t loop(List& l, std::size_t i, int next) {
        Stmt& s = l[i];
        const int again = place();
        s.after = next;
        s.again = again_[s.node] = again;
        List& b = s.body;
        const std::size_t size = b.size();
        // while (c) { ... }: it starts with "if (!c) leave", or is "if (c) { ... } leave"
        if (size > 1 && b[0].kind == S::If && only_jump(b[0].body, next)) {
            s.loop = Loop::While;
            s.e = make_not(b[0].e);
            take_out(b, 0);
        } else if (size == 2 && b[0].kind == S::If && b[1].kind == S::Jump && resolve(b[1]) == next) {
            s.loop = Loop::While;
            s.e = b[0].e;
            List body = std::move(b[0].body);
            b = std::move(body);
        } else if (size >= 2 && b[size - 1].kind == S::Jump && b[size - 2].kind == S::If &&
                   b[size - 2].body.size() == 1 && b[size - 2].body[0].kind == S::Jump && repeats(b, s.node) == 1) {
            // do { ... } while (c): it ends with "if (c) again; leave" (or the other way round)
            const int then = resolve(b[size - 2].body[0]), rest = resolve(b[size - 1]);
            if ((then == again && rest == next) || (then == next && rest == again)) {
                s.loop = Loop::DoWhile;
                s.e = then == again ? b[size - 2].e : make_not(b[size - 2].e);
                cut(b, size - 2);
            }
        }
        std::size_t at = i;
        if (s.loop == Loop::While && for_loop(l, i)) {
            at = i - 1;
        }
        simplify(l[at].body, again);
        return at;
    }

    /// i = 0; while (i < n) { ...; i++; } as a for loop. True when the statement before went into it.
    bool for_loop(List& l, std::size_t i) {
        Stmt& s = l[i];
        List& b = s.body;
        const std::size_t n = b.size();
        if (n < 2 || b[n - 1].kind != S::Jump || !b[n - 1].cont || b[n - 1].node != s.node || b[n - 2].kind != S::Expr ||
            repeats(b, s.node) != 1) {
            return false;
        }
        const E step = b[n - 2].e;
        if ((step->kind != X::Increment && step->kind != X::Assign) || step->a[0]->kind != X::Local ||
            !reads(s.e, step->a[0]->var)) {
            return false;
        }
        const bool starts = i > 0 && stores(l[i - 1], step->a[0]->var);
        if (!starts && step->kind != X::Increment) {
            return false;
        }
        s.loop = Loop::For;
        s.second = step;
        cut(b, n - 2);
        if (starts) {
            s.init = l[i - 1].e;
            take_out(l, i - 1);
        }
        return starts;
    }

    void cases(Stmt& s, int next) {
        s.after = next;
        const std::size_t n = s.cases.size();
        std::vector<int> entry(n + 1, next);
        for (std::size_t k = 1; k < n; ++k) {
            entry[k] = place();
            if (s.cases[k].here) {
                after_[s.cases[k].target] = entry[k];
            }
        }
        for (std::size_t k = 0; k < n; ++k) {
            simplify(s.cases[k].body, entry[k + 1]);
            if (k + 1 < n) {
                wrap(s.cases[k].body, entry[k + 1]);
            }
        }
        // a default that does nothing (nothing falls into it but what would end anyway)
        for (std::size_t k = 0; k < s.cases.size(); ++k) {
            const Case& c = s.cases[k];
            const bool leaves = c.body.size() == 1 && c.body[0].kind == S::Jump && c.body[0].target == next;
            const bool falls_in = k > 0 && completes(s.cases[k - 1].body);
            if (c.is_default && ((c.body.empty() && k + 1 == s.cases.size()) || (leaves && !falls_in))) {
                s.cases.erase(s.cases.begin() + static_cast<std::ptrdiff_t>(k));
                break;
            }
        }
    }

    // ---- jumps as break and continue ----

    void express(List& l, std::vector<Stmt*>& around, int end) {
        const Deeper deeper(budget_);
        for (Stmt& s : l) {
            budget_.spend();
            if (s.kind == S::Jump) {
                express(s, around, end);
                continue;
            }
            const bool goal = s.kind == S::Loop || s.kind == S::Switch || s.kind == S::Block;
            if (goal) {
                around.push_back(&s);
            }
            express(s.body, around, end);
            for (Case& c : s.cases) {
                express(c.body, around, end);
            }
            for (Catch& c : s.catches) {
                express(c.body, around, end);
            }
            express(s.other, around, end);
            if (goal) {
                around.pop_back();
            }
        }
    }

    void express(Stmt& j, std::vector<Stmt*>& around, int end) {
        bool in_loop = false, in_any = false;
        for (std::size_t i = around.size(); i-- > 0;) {
            Stmt& s = *around[i];
            const bool cont = s.kind == S::Loop && s.again == j.target;
            if (cont || (s.kind != S::Block && s.after == j.target)) {
                j.cont = cont;
                name(j, s, cont ? in_loop : in_any);
                return;
            }
            in_loop = in_loop || s.kind == S::Loop;
            in_any = in_any || s.kind != S::Block;
        }
        for (std::size_t i = around.size(); i-- > 0;) {
            if (around[i]->kind == S::Block && around[i]->after == j.target) {
                j.cont = false;
                name(j, *around[i], true);
                return;
            }
        }
        if (j.target == end && return_type(m_.desc) == "V") {
            j.kind = S::Return;
            return;
        }
        unsupported("a jump can't be written in Java");
    }

    void name(Stmt& j, Stmt& s, bool needed) {
        if (needed) {
            if (s.label == 0) {
                s.label = ++labels_;
            }
            s.labelled = j.labelled = true;
            j.label = s.label;
        }
    }

    /// Blocks no jump names any more.
    void unwrap(List& l) {
        const Deeper deeper(budget_);
        List out;
        for (Stmt& s : l) {
            budget_.spend();
            unwrap(s.body);
            unwrap(s.other);
            for (Case& c : s.cases) {
                unwrap(c.body);
            }
            for (Catch& c : s.catches) {
                unwrap(c.body);
            }
            if (s.kind == S::Block && s.label == 0) {
                List body = std::move(s.body);
                std::move(body.begin(), body.end(), std::back_inserter(out));
            } else {
                out.push_back(std::move(s));
            }
        }
        l = std::move(out);
    }

    // ---- idioms ----

    int count(const V& v) const {
        const auto it = uses_.find(v.get());
        return it == uses_.end() ? 0 : it->second;
    }

    void tidy(List& root) {
        uses_.clear();
        each_expr(root, [&](const E& e) {
            budget_.spend();
            if (e->var) {
                ++uses_[e->var.get()];
            }
        });
        tidy_list(root);
        // "return;" at the very end says nothing
        if (!root.empty() && root.back().kind == S::Return && !root.back().e) {
            root.pop_back();
        }
    }

    void tidy_list(List& l) {
        const Deeper deeper(budget_);
        for (std::size_t i = 0; i < l.size(); ++i) {
            budget_.spend();
            tidy_list(l[i].body);
            tidy_list(l[i].other);
            for (Case& c : l[i].cases) {
                tidy_list(c.body);
            }
            for (Catch& c : l[i].catches) {
                tidy_list(c.body);
                // catch (T t) { e = t; ... }: the variable is the parameter
                if (!c.body.empty() && stores(c.body[0]) && is_local(c.body[0].e->a[1], c.var) && count(c.var) == 1) {
                    const std::string type = c.var->type;
                    c.var = c.body[0].e->a[0]->var;
                    if (c.var->synthetic) {
                        c.var->type = type;
                    }
                    take_out(c.body, 0);
                }
            }
            Stmt& s = l[i];
            const bool stored = i > 0 && stores(l[i - 1]);
            if (s.kind == S::Return && s.e && s.e->kind == X::Local && s.e->var->synthetic && stored &&
                stores(l[i - 1], s.e->var) && count(s.e->var) == 2) {
                s.e = l[i - 1].e->a[1];
                take_out(l, --i);
            } else if (s.kind == S::Try && s.try_kind == TryKind::Lock) {
                if (i == 0 || l[i - 1].kind != S::Lock) {
                    unsupported("a lock can't be followed");
                }
                const E lock = l[i - 1].e;
                s.e = lock->kind == X::Assign && lock->a[0]->kind == X::Local ? lock->a[1] : lock;
                take_out(l, --i);
            } else if (s.kind == S::Try && s.try_kind == TryKind::Resource) {
                if (!stored) {
                    unsupported("a resource can't be followed");
                }
                s.var = l[i - 1].e->a[0]->var;
                s.second = l[i - 1].e->a[1];
                take_out(l, --i);
            } else if (s.kind == S::If && s.other.empty() && s.body.size() == 1 && s.body[0].kind == S::Throw &&
                       s.body[0].e->kind == X::New && s.body[0].e->owner == "java/lang/AssertionError") {
                assertion(s);
            } else if (s.kind == S::Loop) {
                if (s.loop == Loop::For && !s.init && stored && stores(l[i - 1], s.second->a[0]->var)) {
                    s.init = l[i - 1].e;
                    take_out(l, --i);
                }
                i = for_each(l, i);
            } else if (s.kind == S::Switch) {
                i = string_switch(l, i);
            }
        }
    }

    /// if (!$assertionsDisabled && !c) throw new AssertionError(m)
    static void assertion(Stmt& s) {
        E c = s.e;
        std::vector<E> rest;
        while (c->kind == X::Binary && c->op == "&&") {
            rest.insert(rest.begin(), c->a[1]);
            c = E(c->a[0]);
        }
        bool positive = true;
        c = tested(c, positive);
        if (positive || c->kind != X::Field || c->name != "$assertionsDisabled") {
            return;
        }
        E failed;
        for (const E& r : rest) {
            failed = failed ? binary("&&", "Z", failed, r) : r;
        }
        const E thrown = s.body[0].e;
        s.kind = S::Assert;
        s.e = failed ? make_not(failed) : number(0, "Z");
        s.second = thrown->a.empty() ? nullptr : thrown->a[0];
        s.body.clear();
    }

    std::size_t for_each(List& l, std::size_t i) {
        Stmt& s = l[i];
        if (s.body.empty() || !stores(s.body[0])) {
            return i;
        }
        // for (Iterator it = x.iterator(); it.hasNext();) { T v = (T) it.next(); ... }
        if (s.loop == Loop::While && s.e->kind == X::Binary && s.e->a[0]->kind == X::Call && i > 0) {
            bool positive = true;
            const E test = tested(s.e, positive);
            E value = s.body[0].e->a[1];
            while (value->kind == X::Cast ||
                   (value->kind == X::Call && value->a.size() == 1 && !value->flag && value->name.ends_with("Value"))) {
                value = E(value->a[0]);
            }
            if (positive && test->kind == X::Call && test->name == "hasNext" && test->a.size() == 1 &&
                test->a[0]->kind == X::Local) {
                const V it = test->a[0]->var;
                const E from = stores(l[i - 1], it) ? l[i - 1].e->a[1] : E();
                if (from && it->synthetic && count(it) == 3 && value->kind == X::Call && value->name == "next" &&
                    value->a.size() == 1 && is_local(value->a[0], it) && from->kind == X::Call &&
                    from->name == "iterator" && from->a.size() == 1 && !from->flag) {
                    s.loop = Loop::ForEach;
                    s.var = s.body[0].e->a[0]->var;
                    s.e = from->a[0];
                    take_out(s.body, 0);
                    take_out(l, i - 1);
                    return i - 1;
                }
            }
        }
        // T[] a = x; int n = a.length; for (int k = 0; k < n; k++) { T v = a[k]; ... }
        if (s.loop == Loop::For && s.init && i > 1 && s.second->kind == X::Increment && s.e->kind == X::Binary &&
            s.e->op == "<" && s.e->a[0]->kind == X::Local && s.e->a[1]->kind == X::Local) {
            const V k = s.init->a[0]->var, n = s.e->a[1]->var;
            const E value = s.body[0].e->a[1];
            const E length = stores(l[i - 1], n) ? l[i - 1].e->a[1] : E();
            if (length && length->kind == X::Length && length->a[0]->kind == X::Local && k->synthetic && n->synthetic &&
                is_local(s.e->a[0], k) && is_int_const(s.init->a[1], 0) && count(k) == 4 && count(n) == 2 &&
                value->kind == X::Index && is_local(value->a[1], k)) {
                const V a = length->a[0]->var;
                if (a->synthetic && count(a) == 3 && stores(l[i - 2], a) && is_local(value->a[0], a)) {
                    s.loop = Loop::ForEach;
                    s.var = s.body[0].e->a[0]->var;
                    s.e = l[i - 2].e->a[1];
                    s.init = s.second = nullptr;
                    take_out(s.body, 0);
                    take_out(l, i - 2, 2);
                    return i - 2;
                }
            }
        }
        return i;
    }

    /// "if (text.equals("a")) index = 0;": the string each index stands for.
    static void equal_strings(const List& l, const V& text, const V& index, std::map<std::int64_t, std::string>& out) {
        for (const Stmt& s : l) {
            if (s.kind != S::If) {
                continue;
            }
            bool positive = true;
            const E c = tested(s.e, positive);
            const List& then = positive ? s.body : s.other;
            if (c->kind == X::Call && c->name == "equals" && c->a.size() == 2 && is_local(c->a[0], text) &&
                c->a[1]->kind == X::String && !then.empty() && stores(then[0], index) &&
                then[0].e->a[1]->kind == X::Number) {
                out[then[0].e->a[1]->number] = c->a[1]->name;
            }
            equal_strings(positive ? s.other : s.body, text, index, out);
        }
    }

    /// s = x; k = -1; switch (s.hashCode()) {...sets k...} switch (k) {...}: the compiler's switch on a string.
    std::size_t string_switch(List& l, std::size_t i) {
        if (i < 3 || l[i].e->kind != X::Local || !l[i].e->var->synthetic || l[i - 1].kind != S::Switch) {
            return i;
        }
        const V index = l[i].e->var;
        const Stmt& hash = l[i - 1];
        if (hash.e->kind != X::Call || hash.e->name != "hashCode" || hash.e->a.size() != 1 ||
            hash.e->a[0]->kind != X::Local) {
            return i;
        }
        const V text = hash.e->a[0]->var;
        if (!stores(l[i - 2], index) || !stores(l[i - 3], text)) {
            return i;
        }
        std::map<std::int64_t, std::string> labels;
        for (const Case& c : hash.cases) {
            equal_strings(c.body, text, index, labels);
        }
        for (const Case& c : l[i].cases) {
            for (const std::int64_t v : c.values) {
                if (labels.count(v) == 0) {
                    return i;
                }
            }
        }
        for (Case& c : l[i].cases) {
            for (const std::int64_t v : c.values) {
                c.labels.push_back("\"" + labels[v]);  // the quote says: a string, still to be escaped
            }
        }
        l[i].e = l[i - 3].e->a[1];
        take_out(l, i - 3, 3);
        return i - 3;
    }

    const ClassFile& c_;
    const Member& m_;
    Budget& budget_;
    Code code_;
    std::vector<Region> regions_;
    std::vector<Block> blocks_;
    std::vector<int> block_of_;
    // variables
    std::vector<std::string> param_types_;
    std::vector<Access> access_;
    std::vector<int> parent_;
    std::map<int, int> debug_of_;
    std::map<int, V> vars_;
    std::vector<V> extra_, params_;
    bool has_this_ = false;
    // the graph
    std::vector<Node> nodes_;
    int entry_ = 0, now_ = 0;
    std::vector<E> stack_;
    std::map<std::pair<int, int>, V> caught_;
    std::map<int, int> switch_of_;
    std::set<int> materialize_, spill_;
    std::vector<std::vector<int>> preds_, children_;
    std::vector<int> rpo_, number_, idom_;
    std::vector<bool> header_, merge_, falls_, written_;
    // the text
    int fresh_ = 0, labels_ = 0;
    std::map<int, int> after_, again_;
    std::map<const Var*, int> uses_;
};

}  // namespace

Method decompile_method(const ClassFile& c, const Member& m, Budget& budget) {
    return Decompiler(c, m, budget).run();
}

std::string bytecode_listing(const ClassFile& c, const Member& m, std::size_t max_lines) {
    const Code code = read_code(c, m);
    std::string out;
    std::size_t lines = 0;
    for (const Ins& i : code.ins) {
        if (++lines > max_lines) {
            out += "...\n";
            break;
        }
        out += std::to_string(i.pc) + ": " + kNames[i.op];
        if (is_load(i.op) || is_store(i.op) || i.op == RET || i.op == 16 || i.op == 17 || i.op == 188 || is_if(i.op) ||
            i.op == GOTO || i.op == JSR) {
            out += " " + std::to_string(i.a);
        } else if (i.op == IINC) {
            out += " " + std::to_string(i.a) + " by " + std::to_string(i.b);
        } else if (is_switch(i.op)) {
            for (const auto& [value, target] : i.cases) {
                out += " " + std::to_string(value) + ":" + std::to_string(target);
            }
            out += " default:" + std::to_string(i.fallback);
        } else if (i.op >= GETSTATIC && i.op <= INVOKEINTERFACE) {
            const Ref r = c.ref(z(i.a));
            out += " " + r.owner + "." + r.name + " " + r.desc;
        } else if (i.op == INVOKEDYNAMIC) {
            const Ref r = c.name_and_type(c.at(z(i.a), TagInvokeDynamic).b);
            out += " " + r.name + " " + r.desc;
        } else if (i.op == NEW || i.op == 189 || i.op == 192 || i.op == 193 || i.op == 197) {
            out += " " + c.class_name(z(i.a));
        } else if (i.op >= 18 && i.op <= 20) {
            const Constant& k = c.any(z(i.a));
            out += " ";
            if (k.tag == TagString || k.tag == TagClass) {
                out += c.utf8(k.a);
            } else {
                out += k.tag == TagFloat || k.tag == TagDouble ? std::to_string(k.real) : std::to_string(k.number);
            }
        }
        out += "\n";
    }
    for (const Handler& h : code.handlers) {
        out += "exceptions " + std::to_string(h.start) + "-" + std::to_string(h.end) + " to " + std::to_string(h.target) +
               (h.type.empty() ? std::string(" any") : " " + h.type) + "\n";
    }
    return out;
}

}  // namespace fileem::java
