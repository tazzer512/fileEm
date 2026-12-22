#include "core/java_decompiler.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <utility>

#include "core/java_ast.h"

namespace fileem::java {

namespace {

constexpr int kMaxTypeDepth = 60;

bool is_keyword(const std::string& s) {
    static const std::set<std::string> words = {
        "abstract", "assert", "boolean", "break", "byte", "case", "catch", "char", "class", "const", "continue",
        "default", "do", "double", "else", "enum", "extends", "final", "finally", "float", "for", "goto", "if",
        "implements", "import", "instanceof", "int", "interface", "long", "native", "new", "package", "private",
        "protected", "public", "return", "short", "static", "strictfp", "super", "switch", "synchronized", "this",
        "throw", "throws", "transient", "try", "void", "volatile", "while", "true", "false", "null", "_"};
    return words.count(s) != 0;
}

/// A name from the file as it is shown: nothing that would break the line or the layout.
std::string clean(const std::string& name) {
    std::string out;
    for (const char c : name) {
        const auto b = static_cast<unsigned char>(c);
        const bool ok = b >= 0x80 || (b >= '0' && b <= '9') || (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') ||
                        b == '_' || b == '$' || b == '-' || b == '.';
        out += ok ? c : '_';
    }
    return out.empty() ? "_" : out;
}

/// Code points of (almost) UTF-8; a broken byte is itself, a lone surrogate its number.
char32_t next_char(const std::string& s, std::size_t& at) {
    const auto b = [&](std::size_t i) { return static_cast<std::uint32_t>(static_cast<unsigned char>(s[i])); };
    const std::uint32_t c = b(at);
    const std::size_t n = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 0;
    if (n == 0 || at + n >= s.size() + (n == 0 ? 1 : 0)) {
        ++at;
        return c;
    }
    std::uint32_t cp = c & (0x3Fu >> n);
    for (std::size_t k = 1; k <= n; ++k) {
        if ((b(at + k) & 0xC0) != 0x80) {
            ++at;
            return c;
        }
        cp = (cp << 6) | (b(at + k) & 0x3F);
    }
    at += n + 1;
    return cp;
}

void escape(std::string& out, const std::string& s, std::size_t from, std::size_t to, char32_t c, char quote) {
    static const char* const digits = "0123456789abcdef";
    const auto unicode = [&](std::uint32_t v) {
        out += "\\u";
        for (int k = 12; k >= 0; k -= 4) {
            out += digits[(v >> k) & 15];
        }
    };
    switch (c) {
        case '\n': out += "\\n"; return;
        case '\r': out += "\\r"; return;
        case '\t': out += "\\t"; return;
        case '\b': out += "\\b"; return;
        case '\f': out += "\\f"; return;
        case '\\': out += "\\\\"; return;
        default: break;
    }
    if (c == static_cast<char32_t>(quote)) {
        out += '\\';
        out += quote;
        return;
    }
    // control, invisible and direction characters are written out; so is what isn't a character
    const bool hidden = c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0xAD || (c >= 0x200B && c <= 0x200F) ||
                        (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) || (c >= 0xD800 && c < 0xE000) ||
                        c == 0xFEFF || (c >= 0xFFF0 && c <= 0xFFFF);
    if (hidden || (c >= 0x80 && to - from == 1) || c > 0x10FFFF) {
        unicode(static_cast<std::uint32_t>(c) & 0xFFFF);
    } else {
        out.append(s, from, to - from);
    }
}

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (std::size_t at = 0; at < s.size();) {
        const std::size_t from = at;
        const char32_t c = next_char(s, at);
        escape(out, s, from, at, c, '"');
    }
    return out + "\"";
}

std::string character(std::int64_t v) {
    std::string raw;
    const auto c = static_cast<std::uint32_t>(v & 0xFFFF);
    if (c < 0x80) {
        raw += static_cast<char>(c);
    } else if (c < 0x800) {
        raw += static_cast<char>(0xC0 | (c >> 6));
        raw += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        raw += static_cast<char>(0xE0 | (c >> 12));
        raw += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        raw += static_cast<char>(0x80 | (c & 0x3F));
    }
    std::string out = "'";
    escape(out, raw, 0, raw.size(), c, '\'');
    return out + "'";
}

std::string real_number(double v, bool single) {
    const std::string box = single ? "Float" : "Double";
    if (std::isnan(v)) {
        return box + ".NaN";
    }
    if (std::isinf(v)) {
        return box + (v > 0 ? ".POSITIVE_INFINITY" : ".NEGATIVE_INFINITY");
    }
    char buffer[64];
    const auto r = single ? std::to_chars(buffer, buffer + sizeof buffer, static_cast<float>(v))
                          : std::to_chars(buffer, buffer + sizeof buffer, v);
    std::string s(buffer, r.ptr);
    if (s.find_first_of(".e") == std::string::npos) {
        s += ".0";
    }
    return single ? s + "F" : s;
}

const char* primitive(char c) {
    switch (c) {
        case 'B': return "byte";
        case 'C': return "char";
        case 'D': return "double";
        case 'F': return "float";
        case 'I': return "int";
        case 'J': return "long";
        case 'S': return "short";
        case 'Z': return "boolean";
        case 'V': return "void";
        default: return nullptr;
    }
}

/// Operator precedence, as in the language: higher binds tighter.
enum Prec { PAssign = 1, PTernary, POr, PAnd, PBitOr, PXor, PBitAnd, PEqual, PCompare, PShift, PAdd, PMultiply, PUnary, PPrimary };

int precedence(const std::string& op) {
    static const std::map<std::string, int> table = {
        {"||", POr}, {"&&", PAnd}, {"|", PBitOr}, {"^", PXor}, {"&", PBitAnd}, {"==", PEqual}, {"!=", PEqual},
        {"<", PCompare}, {">", PCompare}, {"<=", PCompare}, {">=", PCompare}, {"<<", PShift}, {">>", PShift},
        {">>>", PShift}, {"+", PAdd}, {"-", PAdd}, {"*", PMultiply}, {"/", PMultiply}, {"%", PMultiply}};
    const auto it = table.find(op);
    return it == table.end() ? PAssign : it->second;
}

struct Printer {
    const ClassFile& c;
    const Options& options;
    Decompiled out;
    Budget budget;
    std::string package;
    std::map<std::string, std::string> inner;     // internal name -> the name it is written with, for nested classes
    std::map<std::string, std::string> imports;   // simple name -> internal name of the outermost class
    std::set<std::string> anonymous;
    std::set<std::string> inlined;                // lambda methods written where they are used
    std::string text;
    int indent = 0;
    std::set<std::string> locals;                 // names in use in the method being printed
    std::string returns;                          // its return type
    std::string own;                              // this class's simple name
    std::string outer;                            // the class around it, when it is an inner (non-static) one
    std::map<std::string, std::map<std::int64_t, std::string>> enum_numbers;

    Printer(const ClassFile& file, const Options& o) : c(file), options(o) {}

    // ---- names and types ----

    static std::string after_last(const std::string& s, char ch) {
        const auto at = s.rfind(ch);
        return at == std::string::npos ? s : s.substr(at + 1);
    }

    void read_inner_classes() {
        const Attribute* a = find(c.attributes, "InnerClasses");
        if (a == nullptr) {
            return;
        }
        struct Row {
            std::string name, outer, simple;
            int access;
        };
        std::map<std::string, Row> rows;
        Reader in(a->data);
        for (int n = in.u2(); n > 0; --n) {
            Row r;
            r.name = c.class_name(in.u2());
            const auto o = in.u2(), s = in.u2();
            r.outer = o != 0 ? c.class_name(o) : "";
            r.simple = s != 0 ? c.utf8(s) : "";
            r.access = in.u2();
            rows[r.name] = r;
        }
        for (const auto& [name, row] : rows) {
            if (row.simple.empty()) {
                anonymous.insert(name);
                continue;
            }
            std::string path = clean(row.simple);
            std::string at = row.outer;
            for (int depth = 0; depth < 20 && !at.empty(); ++depth) {
                const auto up = rows.find(at);
                if (up == rows.end()) {
                    break;
                }
                path = clean(up->second.simple.empty() ? after_last(at, '/') : up->second.simple) + "." + path;
                at = up->second.outer;
            }
            if (!row.outer.empty()) {
                inner[name] = at.empty() ? path : at + "\n" + path;  // the outermost class, then the way in
            }
            if (name == c.name) {
                own = clean(row.simple);
                if (!row.outer.empty() && (row.access & (AccStatic | AccInterface)) == 0) {
                    outer = row.outer;
                }
            }
        }
    }

    static std::string dots(std::string s) {
        std::replace(s.begin(), s.end(), '/', '.');
        return clean(s);
    }

    /// The name a class is written with; it is imported when its simple name is free.
    std::string class_text(const std::string& name) {
        if (name == c.name) {
            return own;
        }
        std::string top = name, rest;
        if (const auto it = inner.find(name); it != inner.end()) {
            const auto cut = it->second.find('\n');
            if (cut == std::string::npos) {
                return it->second;
            }
            top = it->second.substr(0, cut);
            rest = "." + it->second.substr(cut + 1);
            if (top == c.name) {
                return rest.substr(1);
            }
        }
        const auto slash = top.rfind('/');
        const std::string simple = clean(slash == std::string::npos ? top : top.substr(slash + 1));
        const auto added = imports.emplace(simple, top);
        if (simple != own && added.first->second == top) {
            return simple + rest;
        }
        return dots(top) + rest;
    }

    std::string type_text(const std::string& desc) {
        std::size_t at = 0;
        while (at < desc.size() && desc[at] == '[') {
            ++at;
        }
        std::string s;
        if (at < desc.size() && desc[at] == 'L') {
            s = class_text(desc.substr(at + 1, desc.find(';', at) - at - 1));
        } else {
            const char* p = at < desc.size() ? primitive(desc[at]) : nullptr;
            s = p != nullptr ? p : "Object";
        }
        if (at > 255) {
            throw BadClass("a type is damaged");
        }
        for (; at > 0; --at) {
            s += "[]";
        }
        return s;
    }

    // generic signatures (JVMS 4.7.9.1): `at` moves past what is read
    std::string signature_type(const std::string& s, std::size_t& at, int depth = 0) {
        budget.spend();
        if (at >= s.size() || depth > kMaxTypeDepth) {
            throw BadClass("a generic type is damaged");
        }
        const char ch = s[at++];
        if (const char* p = primitive(ch)) {
            return p;
        }
        if (ch == '[') {
            return signature_type(s, at, depth + 1) + "[]";
        }
        if (ch == 'T') {
            const auto end = s.find(';', at);
            if (end == std::string::npos) {
                throw BadClass("a generic type is damaged");
            }
            const std::string name = clean(s.substr(at, end - at));
            at = end + 1;
            return name;
        }
        if (ch != 'L') {
            throw BadClass("a generic type is damaged");
        }
        std::string name, out_text;
        for (;;) {
            const auto end = s.find_first_of("<;.", at);
            if (end == std::string::npos) {
                throw BadClass("a generic type is damaged");
            }
            name += (name.empty() ? "" : "$") + s.substr(at, end - at);
            at = end;
            if (out_text.empty()) {
                out_text = class_text(name);
            } else {
                out_text += "." + clean(after_last(name, '$'));
            }
            if (s[at] == '<') {
                ++at;
                out_text += "<";
                for (bool first = true; at < s.size() && s[at] != '>'; first = false) {
                    out_text += first ? "" : ", ";
                    if (s[at] == '*') {
                        out_text += "?";
                        ++at;
                    } else if (s[at] == '+' || s[at] == '-') {
                        out_text += s[at++] == '+' ? "? extends " : "? super ";
                        out_text += signature_type(s, at, depth + 1);
                    } else {
                        out_text += signature_type(s, at, depth + 1);
                    }
                }
                out_text += ">";
                ++at;
            }
            if (at >= s.size() || (s[at] != ';' && s[at] != '.')) {
                throw BadClass("a generic type is damaged");
            }
            if (s[at++] == ';') {
                return out_text;
            }
        }
    }

    /// "<T extends Comparable<T>, U>", or nothing.
    std::string type_parameters(const std::string& s, std::size_t& at) {
        if (at >= s.size() || s[at] != '<') {
            return {};
        }
        std::string r = "<";
        ++at;
        while (at < s.size() && s[at] != '>') {
            const auto colon = s.find(':', at);
            if (colon == std::string::npos) {
                throw BadClass("a generic type is damaged");
            }
            r += (r.size() > 1 ? ", " : "") + clean(s.substr(at, colon - at));
            at = colon;
            for (bool first = true; at < s.size() && s[at] == ':';) {
                ++at;
                if (at < s.size() && s[at] == ':') {
                    continue;  // no class bound, an interface's follows
                }
                const std::string bound = signature_type(s, at);
                if (bound != "Object") {
                    r += (first ? " extends " : " & ") + bound;
                    first = false;
                }
            }
        }
        ++at;
        return r + ">";
    }

    std::string signature_of(const std::vector<Attribute>& attributes) const {
        const Attribute* a = find(attributes, "Signature");
        if (a == nullptr) {
            return {};
        }
        Reader in(a->data);
        return c.utf8(in.u2());
    }

    std::string var_type(const Var& v) {
        if (!v.signature.empty()) {
            try {
                std::size_t at = 0;
                return signature_type(v.signature, at);
            } catch (const BadClass&) {
            }
        }
        return type_text(v.type.empty() ? "Ljava/lang/Object;" : v.type);
    }

    // ---- lines ----

    void line(const std::string& s) {
        text.append(static_cast<std::size_t>(indent) * 4, ' ');
        text += s;
        text += '\n';
        budget.spend(static_cast<std::int64_t>(s.size() / 16) + 1);
        if (text.size() > MAX_JAVA_BYTES) {
            throw Unsupported("it is too long");
        }
    }

    // ---- expressions ----

    std::string operand(const E& e, int prec, const std::string& want = {}) {
        std::string s;
        const int p = put(s, e, want);
        return p < prec ? "(" + s + ")" : s;
    }

    static const std::string& type_of(const E& e) { return e->kind == X::Local && !e->var->alias ? e->var->type : e->type; }

    static bool simple_bit(const E& e) {
        return e->kind == X::Number && (e->number == 0 || e->number == 1) && e->type != "F" && e->type != "D";
    }

    std::string arguments(const Expr& e, std::size_t from, const std::string& desc, std::size_t skip = 0) {
        const std::vector<std::string> types = parameters(desc);
        std::string s = "(";
        for (std::size_t i = from + skip; i < e.a.size(); ++i) {
            const std::size_t k = i - from;
            const E inside = boxes_arguments(e) ? unboxed(e.a[i]) : nullptr;
            const E& x = inside ? inside : e.a[i];
            const std::string want = k < types.size() ? types[k] : "";
            // f("%s", new Object[] {a, b}) was f("%s", a, b)
            if (i + 1 == e.a.size() && x->kind == X::NewArray && x->body && x->body->size() > 1 && spreads(e) &&
                static_cast<std::int64_t>(x->body->size()) == x->a[0]->number) {
                for (const Stmt& v : *x->body) {
                    const E plain = unboxed(v.e);
                    s += (s.size() > 1 ? ", " : "") + operand(plain ? plain : v.e, PAssign, plain ? "" : want.substr(want.empty() ? 0 : 1));
                }
                break;
            }
            s += s.size() > 1 ? ", " : "";
            if (x->kind == X::Number && (want == "B" || want == "S")) {
                s += want == "B" ? "(byte) " : "(short) ";
                s += operand(x, PUnary);
            } else {
                s += operand(x, PAssign, want);
            }
        }
        return s + ")";
    }

    /// The well-known methods that take any number of arguments.
    bool spreads(const Expr& e) const {
        static const std::set<std::string> names = {"java/lang/String.format", "java/io/PrintStream.printf",
                                                    "java/util/Arrays.asList", "java/util/List.of", "java/util/Set.of",
                                                    "java/util/stream/Stream.of", "java/nio/file/Path.of",
                                                    "java/nio/file/Paths.get", "java/lang/String.formatted",
                                                    "java/lang/Class.getMethod", "java/lang/Class.getDeclaredMethod",
                                                    "java/lang/reflect/Method.invoke"};
        if (e.owner == c.name) {
            const std::string& n = e.kind == X::New ? std::string("<init>") : e.name;
            return std::any_of(c.methods.begin(), c.methods.end(), [&](const Member& m) {
                return m.name == n && m.desc == e.desc && (m.access & AccVarargs) != 0;
            });
        }
        return e.kind == X::Call && names.count(e.owner + "." + e.name) != 0;
    }

    /// Appends `e`; the precedence of what was written. `want`: the type it goes into.
    int put(std::string& s, const E& e, const std::string& want = {}) {
        const Deeper deeper(budget);
        if (want.size() > 2 && e->kind == X::Call && want.compare(1, want.size() - 2, e->owner) == 0) {
            if (const E plain = unboxed(e)) {
                return put(s, plain);
            }
        }
        budget.spend(static_cast<std::int64_t>(s.size() / 256) + 1);
        switch (e->kind) {
            case X::Number:
                return put_number(s, *e, want);
            case X::String:
                s += quoted(e->name);
                return PPrimary;
            case X::Null:
                s += "null";
                return PPrimary;
            case X::This:
                s += "this";
                return PPrimary;
            case X::ClassLiteral:
                s += type_text(e->desc) + ".class";
                return PPrimary;
            case X::Local:
                if (e->var->alias) {
                    return put(s, e->var->alias, want);
                }
                s += e->var->name.empty() ? "value" : clean(e->var->name);
                return PPrimary;
            case X::Field:
                if (e->flag) {
                    if (e->owner != c.name || locals.count(e->name) != 0) {
                        s += class_text(e->owner) + ".";
                    }
                } else if (e->a[0]->kind == X::This && e->name.starts_with("this$") && !outer.empty()) {
                    s += class_text(outer) + ".this";
                    return PPrimary;
                } else {
                    s += operand(e->a[0], PPrimary) + ".";
                }
                s += clean(e->name);
                return PPrimary;
            case X::Index:
                s += operand(e->a[0], PPrimary) + "[" + operand(e->a[1], PAssign) + "]";
                return PPrimary;
            case X::Length:
                s += operand(e->a[0], PPrimary) + ".length";
                return PPrimary;
            case X::Call:
                return put_call(s, *e);
            case X::New: {
                if (!e->flag) {
                    throw Unsupported("an object's construction can't be followed");
                }
                s += "new " + class_text(e->owner) + (is_generic(e->owner) ? "<>" : "") + arguments(*e, 0, e->desc);
                return PPrimary;
            }
            case X::NewArray:
                return put_array(s, *e);
            case X::Unary: {
                if (e->op == "!") {
                    s += "!" + operand(e->a[0], PUnary, "Z");
                    return PUnary;
                }
                const std::string inside = operand(e->a[0], PUnary);
                s += e->op + (inside[0] == '-' ? "(" + inside + ")" : inside);
                return PUnary;
            }
            case X::Binary:
                return put_binary(s, *e);
            case X::Ternary:
                if (want == "Z" && simple_bit(e->a[1]) && simple_bit(e->a[2]) && e->a[1]->number != e->a[2]->number) {
                    return put(s, e->a[1]->number == 1 ? e->a[0] : make_not(e->a[0]), "Z");  // c ? true : false
                }
                {
                    const std::string t = want.empty() && is_boolean(*e) ? "Z" : want;
                    s += operand(e->a[0], POr, "Z") + " ? " + operand(e->a[1], PTernary, t) + " : " +
                         operand(e->a[2], PTernary, t);
                }
                return PTernary;
            case X::Cast:
                if (e->flag && want == e->desc) {
                    return put(s, e->a[0]);  // the place it goes to widens it
                }
                s += "(" + type_text(e->desc) + ") " + operand(e->a[0], PUnary);
                return PUnary;
            case X::InstanceOf:
                s += operand(e->a[0], PCompare) + " instanceof " + type_text(e->desc);
                return PCompare;
            case X::Assign: {
                const std::string t = type_of(e->a[0]);
                s += operand(e->a[0], PPrimary) + " " + e->op + "= " + operand(e->a[1], PAssign, t);
                return PAssign;
            }
            case X::Increment:
                s += e->flag ? e->op + operand(e->a[0], PPrimary) : operand(e->a[0], PPrimary) + e->op;
                return PUnary;
            case X::Lambda:
                return put_lambda(s, *e);
            case X::MethodRef:
                s += (e->flag || e->a.empty() ? type_name_for_ref(e->owner) : operand(e->a[0], PPrimary)) +
                     "::" + clean(e->name);
                return PPrimary;
            case X::Concat:
                return put_concat(s, *e);
            case X::Compare: {
                const std::string& t = type_of(e->a[0]);
                s += std::string(t == "J" ? "Long" : t == "F" ? "Float" : "Double") + ".compare(" +
                     operand(e->a[0], PAssign) + ", " + operand(e->a[1], PAssign) + ")";
                return PPrimary;
            }
        }
        return PPrimary;
    }

    static bool is_generic(const std::string& name) {
        static const std::set<std::string> names = {
            "ArrayList", "LinkedList", "HashMap", "LinkedHashMap", "TreeMap", "HashSet", "LinkedHashSet", "TreeSet",
            "ArrayDeque", "PriorityQueue", "Vector", "Stack", "WeakHashMap", "IdentityHashMap", "EnumMap", "Hashtable"};
        return name.starts_with("java/util/") && names.count(name.substr(10)) != 0;
    }

    static std::string box_of(const std::string& t) {
        static const std::map<std::string, std::string> boxes = {
            {"I", "java/lang/Integer"}, {"J", "java/lang/Long"},  {"Z", "java/lang/Boolean"}, {"C", "java/lang/Character"},
            {"B", "java/lang/Byte"},    {"S", "java/lang/Short"}, {"F", "java/lang/Float"},   {"D", "java/lang/Double"}};
        const auto it = boxes.find(t);
        return it == boxes.end() ? "" : it->second;
    }
    /// Integer.valueOf(x) that the compiler puts in by itself where an Integer is wanted: x.
    static E unboxed(const E& e) {
        if (e->kind == X::Call && e->flag && e->name == "valueOf" && e->a.size() == 1) {
            const std::string t = parameters(e->desc)[0];
            if (t.size() == 1 && box_of(t) == e->owner && type_of(e->a[0]) == t) {
                return e->a[0];
            }
        }
        return nullptr;
    }
    /// Methods whose arguments are boxed without another overload taking the plain number.
    static bool boxes_arguments(const Expr& e) {
        static const std::set<std::string> names = {"put", "putIfAbsent", "get", "getOrDefault", "containsKey", "contains",
                                                    "offer", "push", "equals", "printf", "format", "asList", "of"};
        return e.kind == X::Call && e.owner.starts_with("java/") && names.count(e.name) != 0;
    }

    std::string type_name_for_ref(const std::string& owner) {
        return !owner.empty() && owner[0] == '[' ? type_text(owner) : class_text(owner);
    }

    static int put_number(std::string& s, const Expr& e, const std::string& want) {
        const std::string& t = e.type;
        if (t == "F" || t == "D") {
            const std::string v = real_number(e.real, t == "F");
            s += v;
            return v[0] == '-' ? PUnary : PPrimary;
        }
        if ((want == "Z" || t == "Z") && (e.number == 0 || e.number == 1)) {
            s += e.number == 1 ? "true" : "false";
            return PPrimary;
        }
        if ((want == "C" || t == "C") && e.number >= 0 && e.number <= 0xFFFF) {
            s += character(e.number);
            return PPrimary;
        }
        if (t == "J") {
            if (e.number == std::numeric_limits<std::int64_t>::min() || e.number == std::numeric_limits<std::int64_t>::max()) {
                s += e.number < 0 ? "Long.MIN_VALUE" : "Long.MAX_VALUE";
                return PPrimary;
            }
            s += std::to_string(e.number) + "L";
        } else if (e.number == std::numeric_limits<std::int32_t>::min() ||
                   e.number == std::numeric_limits<std::int32_t>::max()) {
            s += e.number < 0 ? "Integer.MIN_VALUE" : "Integer.MAX_VALUE";
            return PPrimary;
        } else {
            s += std::to_string(e.number);
        }
        return e.number < 0 ? PUnary : PPrimary;
    }

    int put_binary(std::string& s, const Expr& e) {
        const E &a = e.a[0], &b = e.a[1];
        const std::string& op = e.op;
        const bool equality = op == "==" || op == "!=";
        const bool left = is_boolean(*a), right = is_boolean(*b);
        if (equality && ((left && simple_bit(b)) || (right && simple_bit(a)))) {  // b != 0 on a boolean is b
            const E& x = left ? a : b;
            const bool yes = ((left ? b : a)->number == 1) == (op == "==");
            return put(s, yes ? x : make_not(x), "Z");
        }
        if (op == "^" && left && simple_bit(b) && b->number == 1) {
            return put(s, make_not(a), "Z");
        }
        std::string want_a, want_b;
        if (op == "&&" || op == "||" || ((op == "&" || op == "|" || op == "^") && left && right)) {
            want_a = want_b = "Z";
        } else if (precedence(op) == PEqual || precedence(op) == PCompare) {
            want_a = type_of(b) == "C" ? "C" : left || right ? "Z" : "";
            want_b = type_of(a) == "C" ? "C" : left || right ? "Z" : "";
        } else if (precedence(op) >= PAdd || (precedence(op) >= PBitOr && precedence(op) <= PBitAnd)) {
            // (double) i / n: one cast is enough
            const auto widened = [](const E& x) { return x->kind == X::Cast && x->flag; };
            if (widened(b) && !widened(a) && type_of(a) == b->desc) {
                want_b = b->desc;
            } else if (widened(a) && !widened(b) && type_of(b) == a->desc) {
                want_a = a->desc;
            } else if (widened(a) && widened(b)) {
                want_b = b->desc;
            }
        }
        const int p = precedence(op);
        s += operand(a, p, want_a) + " " + op + " " + operand(b, p + 1, want_b);
        return p;
    }

    int put_concat(std::string& s, const Expr& given) {
        Expr e = given;
        for (E& x : e.a) {  // newer compilers write String.valueOf(x) for x
            if (x->kind == X::Call && x->flag && x->owner == "java/lang/String" && x->name == "valueOf" &&
                x->desc == "(Ljava/lang/Object;)Ljava/lang/String;" &&
                std::any_of(e.a.begin(), e.a.end(), [&](const E& y) { return y != x && type_of(y) == x->type; })) {
                x = E(x->a[0]);
            }
        }
        const auto text_value = [](const E& x) { return type_of(x) == "Ljava/lang/String;"; };
        bool any = text_value(e.a[0]) || (e.a.size() > 1 && text_value(e.a[1]));
        if (!any) {
            s += "\"\" + ";
        }
        bool first = any;
        for (const E& x : e.a) {
            s += first ? "" : s.ends_with(" + ") ? "" : " + ";
            s += operand(x, first && type_of(x) != "" ? PAdd : PMultiply);
            first = false;
        }
        return e.a.size() == 1 && any ? PMultiply : PAdd;
    }

    int put_array(std::string& s, const Expr& e) {
        std::string base = e.type;
        std::size_t dims = 0;
        while (dims < base.size() && base[dims] == '[') {
            ++dims;
        }
        s += "new " + type_text(base.substr(dims));
        if (e.body) {
            for (std::size_t i = 0; i < dims; ++i) {
                s += "[]";
            }
            const std::string want = base.substr(1);
            s += " {";
            for (std::size_t i = 0; i < e.body->size(); ++i) {
                s += (i > 0 ? ", " : "") + operand((*e.body)[i].e, PAssign, want);
            }
            for (std::int64_t i = e.number; i < e.a[0]->number && i < 1000; ++i) {
                s += want == "Z" ? ", false" : want.size() == 1 ? ", 0" : ", null";
            }
            s += "}";
            return PPrimary;
        }
        for (std::size_t i = 0; i < dims; ++i) {
            s += i < e.a.size() ? "[" + operand(e.a[i], PAssign) + "]" : "[]";
        }
        return PPrimary;
    }

    int put_call(std::string& s, const Expr& e) {
        const std::size_t start = s.size();
        if (e.name == "<init>") {
            s += (e.owner == c.name ? "this" : "super") + arguments(e, 1, e.desc);
            return PPrimary;
        }
        if (e.flag) {
            if (e.owner != c.name) {
                s += class_text(e.owner) + ".";
            }
            s += clean(e.name) + arguments(e, 0, e.desc);
            return PPrimary;
        }
        const E& on = e.a[0];
        if (e.special && on->kind == X::This && e.owner != c.name) {
            const bool interface = std::find(c.interfaces.begin(), c.interfaces.end(), e.owner) != c.interfaces.end();
            s += interface ? class_text(e.owner) + ".super." : "super.";
        } else if (on->kind != X::This) {
            const bool lambda = on->kind == X::Lambda || on->kind == X::MethodRef;
            s += lambda ? "((" + type_text(on->type) + ") " + operand(on, PAssign) + ")." : operand(on, PPrimary) + ".";
        }
        s += clean(e.name) + arguments(e, 1, e.desc);
        // these methods give whatever the caller casts to
        if ((e.owner == "java/lang/invoke/VarHandle" || e.owner == "java/lang/invoke/MethodHandle") && e.type != "V" &&
            e.type != "Ljava/lang/Object;" && !e.name.starts_with("compareAndSet") && !e.name.starts_with("weakCompare") &&
            e.desc.find(")Ljava/lang/invoke/") == std::string::npos && (e.name.starts_with("get") || e.name.starts_with("invoke") || e.name.starts_with("compareAndExchange"))) {
            s.insert(start, "(" + type_text(e.type) + ") ");
            return PUnary;
        }
        return PPrimary;
    }

    int put_lambda(std::string& s, const Expr& e) {
        inlined.insert(e.name);
        if (e.params.size() == 1) {
            s += clean(e.params[0]->name);
        } else {
            s += "(";
            for (std::size_t i = 0; i < e.params.size(); ++i) {
                s += (i > 0 ? ", " : "") + clean(e.params[i]->name);
            }
            s += ")";
        }
        s += " -> ";
        const List& body = *e.body;
        if (body.size() == 1 && body[0].before.empty() && body[0].e &&
            (body[0].kind == S::Return || (body[0].kind == S::Expr && !body[0].declares))) {
            s += operand(body[0].e, PAssign, body[0].kind == S::Return ? return_type(e.desc) : "");
            return PAssign;
        }
        std::string kept = std::move(text);
        text.clear();
        const std::string kept_return = std::exchange(returns, return_type(e.desc));
        ++indent;
        statements(body);
        --indent;
        returns = kept_return;
        std::swap(kept, text);
        s += "{\n" + kept + std::string(static_cast<std::size_t>(indent) * 4, ' ') + "}";
        return PAssign;
    }

    // ---- statements ----

    static std::string label(int n) { return n == 1 ? "outer" : "label" + std::to_string(n); }

    std::string condition(const E& e) { return operand(e, PAssign, "Z"); }

    void block(const std::string& head, const List& body, const std::string& tail = "}") {
        line(head + " {");
        ++indent;
        statements(body);
        --indent;
        if (!tail.empty()) {
            line(tail);
        }
    }

    void statements(const List& list) {
        const Deeper deeper(budget);
        for (const Stmt& s : list) {
            for (const V& v : s.before) {
                line(var_type(*v) + " " + clean(v->name) + ";");
            }
            statement(s);
        }
    }

    void statement(const Stmt& s) {
        const std::string named = s.labelled && s.kind != S::Jump ? label(s.label) + ": " : "";
        switch (s.kind) {
            case S::Expr: {
                std::string t;
                if (s.declares) {
                    t = var_type(*s.e->a[0]->var) + " ";
                    const E& v = s.e->a[1];
                    if (v->kind == X::NewArray && v->body && type_of(s.e->a[0]) == v->type) {  // int[] a = {1, 2}
                        std::string array;
                        put(array, v);
                        line(t + clean(s.e->a[0]->var->name) + " = " + array.substr(array.find('{')) + ";");
                        return;
                    }
                }
                if (put(t, s.e) == PUnary && s.e->kind == X::Call) {
                    t = t.substr(t.find(' ') + 1);  // a cast is no statement
                }
                line(t + ";");
                return;
            }
            case S::Return:
                line(s.e ? "return " + operand(s.e, PAssign, returns) + ";" : "return;");
                return;
            case S::Throw:
                line("throw " + operand(s.e, PAssign) + ";");
                return;
            case S::Jump:
                line(std::string(s.cont ? "continue" : "break") + (s.labelled ? " " + label(s.label) : "") + ";");
                return;
            case S::Block:
                block(label(s.label == 0 ? 1 : s.label) + ":", s.body);
                return;
            case S::If:
                if_statement(s);
                return;
            case S::Loop:
                loop(s, named);
                return;
            case S::Switch:
                switch_statement(s, named);
                return;
            case S::Try:
                try_statement(s);
                return;
            case S::Assert:
                line("assert " + condition(s.e) + (s.second ? " : " + operand(s.second, PAssign) : "") + ";");
                return;
            case S::Lock:
                throw Unsupported("a lock can't be followed");
        }
    }

    void if_statement(const Stmt& first) {
        std::string head = "if (";
        for (const Stmt* s = &first;;) {
            block(head + condition(s->e) + ")", s->body, "");
            if (s->other.empty()) {
                break;
            }
            if (s->other.size() == 1 && s->other[0].kind == S::If && s->other[0].before.empty()) {
                s = &s->other[0];
                head = "} else if (";
                continue;
            }
            block("} else", s->other);
            return;
        }
        line("}");
    }

    void loop(const Stmt& s, const std::string& named) {
        switch (s.loop) {
            case Loop::Forever:
                block(named + "while (true)", s.body);
                break;
            case Loop::While:
                block(named + "while (" + condition(s.e) + ")", s.body);
                break;
            case Loop::DoWhile:
                block(named + "do", s.body, "} while (" + condition(s.e) + ");");
                break;
            case Loop::For: {
                std::string init;
                if (s.init) {
                    init = s.declares ? var_type(*s.init->a[0]->var) + " " : "";
                    put(init, s.init);
                }
                block(named + "for (" + init + "; " + condition(s.e) + "; " + operand(s.second, PAssign) + ")", s.body);
                break;
            }
            case Loop::ForEach:
                block(named + "for (" + var_type(*s.var) + " " + clean(s.var->name) + " : " + operand(s.e, PAssign) + ")",
                      s.body);
                break;
        }
    }

    void switch_statement(const Stmt& s, const std::string& named) {
        E value = s.e;
        std::string want = type_of(value);
        const std::map<std::int64_t, std::string>* names = nullptr;
        // switch ($SwitchMap$...[x.ordinal()]): the numbers stand in a class next to this one
        if (value->kind == X::Index && value->a[0]->kind == X::Field && value->a[0]->name.starts_with("$SwitchMap$") &&
            value->a[1]->kind == X::Call && value->a[1]->name == "ordinal") {
            const auto& known = enum_constants(value->a[0]->owner, value->a[0]->name);
            if (!known.empty()) {
                names = &known;
                value = E(value->a[1]->a[0]);
            }
        }
        if (value->kind == X::Call && value->name == "ordinal" && value->a.size() == 1 && !value->flag) {
            const auto& known = enum_order(value->owner);
            if (std::all_of(s.cases.begin(), s.cases.end(), [&](const Case& k) {
                    return std::all_of(k.values.begin(), k.values.end(), [&](std::int64_t v) { return known.count(v) != 0; });
                })) {
                names = &known;
                value = E(value->a[0]);
            }
        }
        line(named + "switch (" + operand(value, PAssign) + ") {");
        ++indent;
        for (const Case& k : s.cases) {
            std::vector<std::string> labels;
            for (std::size_t i = 0; i < k.values.size(); ++i) {
                std::string l;
                if (i < k.labels.size()) {
                    l = quoted(k.labels[i].substr(1));
                } else if (names != nullptr && names->count(k.values[i]) != 0) {
                    l = clean(names->at(k.values[i]));
                } else {
                    Expr n;
                    n.kind = X::Number;
                    n.type = "I";
                    n.number = k.values[i];
                    put_number(l, n, want == "C" ? "C" : "");
                }
                labels.push_back("case " + l + ":");
            }
            if (k.is_default) {
                labels.emplace_back("default:");
            }
            const bool scope = std::any_of(k.body.begin(), k.body.end(), [](const Stmt& t) {
                return !t.before.empty() || (t.kind == S::Expr && t.declares);
            });
            for (std::size_t i = 0; i < labels.size(); ++i) {
                line(labels[i] + (scope && i + 1 == labels.size() ? " {" : ""));
            }
            ++indent;
            statements(k.body);
            --indent;
            if (scope) {
                line("}");
            }
        }
        --indent;
        line("}");
    }

    void try_statement(const Stmt& s) {
        if (s.try_kind == TryKind::Lock) {
            block("synchronized (" + operand(s.e, PAssign) + ")", s.body);
            return;
        }
        // try { try (r) {...} } catch ...: one try
        const Stmt* body = &s;
        std::string head = "try";
        if (s.try_kind == TryKind::Plain && s.body.size() == 1 && s.body[0].kind == S::Try && s.body[0].before.empty() &&
            !(s.catches.empty() && !s.has_finally)) {
            const Stmt& in = s.body[0];
            const bool inside_catches = s.catches.empty() && s.has_finally && in.try_kind == TryKind::Plain && !in.has_finally;
            if (in.try_kind == TryKind::Resource || inside_catches) {
                body = &in;
            }
        }
        if (body->try_kind == TryKind::Resource) {
            head = "try (" + var_type(*body->var) + " " + clean(body->var->name) + " = " + operand(body->second, PAssign) + ")";
        }
        line(head + " {");
        ++indent;
        statements(body->body);
        --indent;
        const auto catches = [&](const Stmt& t) {
            for (const Catch& k : t.catches) {
                std::string types;
                for (const std::string& n : k.types) {
                    types += (types.empty() ? "" : " | ") + class_text(n);
                }
                line("} catch (" + (types.empty() ? "Throwable" : types) + " " + clean(k.var->name) + ") {");
                ++indent;
                statements(k.body);
                --indent;
            }
        };
        if (body != &s) {
            catches(*body);
        }
        catches(s);
        if (s.has_finally) {
            line("} finally {");
            ++indent;
            statements(s.other);
            --indent;
        }
        line("}");
    }

    /// An enum's constants by their number, from its class file next to this one (or this one).
    const std::map<std::int64_t, std::string>& enum_order(const std::string& owner) {
        if (const auto it = enum_numbers.find(owner); it != enum_numbers.end()) {
            return it->second;
        }
        auto& result = enum_numbers[owner];
        const auto add = [&](const ClassFile& e) {
            for (const Member& f : e.fields) {
                if ((f.access & AccEnum) != 0) {
                    result.emplace(static_cast<std::int64_t>(result.size()), f.name);
                }
            }
        };
        if (owner == c.name) {
            add(c);
        } else if (const auto bytes = sibling(owner)) {
            try {
                const ClassFile e = parse(*bytes);
                if (e.name == owner) {
                    add(e);
                }
            } catch (const BadClass&) {
            }
        }
        return result;
    }

    /// The class file of another class of this package: only a plain name, never another path.
    std::optional<std::vector<std::uint8_t>> sibling(const std::string& owner) const {
        const std::string file = after_last(owner, '/');
        const bool here = owner.size() - file.size() == (package.empty() ? 0 : package.size() + 1) && owner.starts_with(package);
        if (!options.sibling || !here || file.empty() || file.find_first_of(std::string("\\:\0", 3)) != std::string::npos) {
            return std::nullopt;
        }
        return options.sibling(file + ".class");
    }

    const std::map<std::int64_t, std::string>& enum_constants(const std::string& owner, const std::string& field) {
        const std::string key = owner + "." + field;
        if (const auto it = enum_numbers.find(key); it != enum_numbers.end()) {
            return it->second;
        }
        auto& result = enum_numbers[key];
        try {
            const auto bytes = sibling(owner);
            if (!bytes) {
                return result;
            }
            const ClassFile other = parse(*bytes);
            for (const Member& m : other.methods) {
                if (m.name != "<clinit>") {
                    continue;
                }
                const Method method = decompile_method(other, m, budget);
                each_expr(method.body, [&](const E& e) {
                    // $SwitchMap$...[Color.RED.ordinal()] = 1
                    if (e->kind == X::Assign && e->a[0]->kind == X::Index && e->a[0]->a[0]->kind == X::Field &&
                        e->a[0]->a[0]->name == field && e->a[1]->kind == X::Number && e->a[0]->a[1]->kind == X::Call &&
                        e->a[0]->a[1]->name == "ordinal" && e->a[0]->a[1]->a[0]->kind == X::Field) {
                        result[e->a[1]->number] = e->a[0]->a[1]->a[0]->name;
                    }
                });
            }
        } catch (const std::runtime_error&) {
            result.clear();
        }
        return result;
    }

    // ---- where variables are declared, and what they are called ----

    using Path = std::vector<std::pair<List*, std::size_t>>;
    struct Seen {
        Path path;
        std::vector<Stmt*> at;
        bool later = false;  // used in statements after it too
    };

    void place(List& list, Path& path, std::vector<Stmt*>& at, std::map<Var*, Seen>& seen, std::vector<V>& order) {
        const Deeper deeper(budget);
        for (std::size_t i = 0; i < list.size(); ++i) {
            Stmt& s = list[i];
            path.emplace_back(&list, i);
            at.push_back(&s);
            const auto look = [&](const E& e) {
                each_expr(e, [&](const E& x) {
                    budget.spend();
                    if (x->var && !x->var->parameter && !x->var->alias) {
                        note(x->var, path, at, seen, order);
                    }
                });
            };
            look(s.init);
            look(s.e);
            look(s.second);
            place(s.body, path, at, seen, order);
            for (Case& k : s.cases) {
                place(k.body, path, at, seen, order);
            }
            for (Catch& k : s.catches) {
                place(k.body, path, at, seen, order);
            }
            place(s.other, path, at, seen, order);
            path.pop_back();
            at.pop_back();
        }
    }

    static void note(const V& v, const Path& path, const std::vector<Stmt*>& at, std::map<Var*, Seen>& seen,
                     std::vector<V>& order) {
        const auto [it, fresh] = seen.emplace(v.get(), Seen{path, at, false});
        if (fresh) {
            order.push_back(v);
            return;
        }
        // the innermost list both are in; there, the earlier statement
        Seen& known = it->second;
        std::size_t n = 0;
        while (n < known.path.size() && n < path.size() && known.path[n] == path[n]) {
            ++n;
        }
        if (n < known.path.size() && n < path.size() && known.path[n].first == path[n].first) {
            ++n;  // the same list, an earlier statement in it
            known.later = true;
        } else if (n < known.path.size()) {
            known.later = false;
        }
        known.path.resize(n);
        known.at.resize(n);
    }

    /// Variables that already have a place: a catch's, a for-each's, a resource's, a lambda's parameters.
    void bound(const List& list, std::set<const Var*>& out_set) {
        for (const Stmt& s : list) {
            if (s.var) {
                out_set.insert(s.var.get());
            }
            for (const Catch& k : s.catches) {
                out_set.insert(k.var.get());
                bound(k.body, out_set);
            }
            for (const Case& k : s.cases) {
                bound(k.body, out_set);
            }
            bound(s.body, out_set);
            bound(s.other, out_set);
        }
        each_expr(list, [&](const E& e) {
            for (const V& p : e->params) {
                out_set.insert(p.get());
            }
        });
    }

    void declare(List& body) {
        std::map<Var*, Seen> seen;
        std::vector<V> order;
        Path path;
        std::vector<Stmt*> at;
        declare_lambdas(body);
        place(body, path, at, seen, order);
        std::set<const Var*> have;
        bound(body, have);
        for (const V& v : order) {
            const Seen& s = seen[v.get()];
            if (have.count(v.get()) != 0 || s.at.empty() || in_lambda_.count(v.get()) != 0) {
                continue;
            }
            Stmt& t = *s.at.back();
            const E& e = t.kind == S::Loop && t.loop == Loop::For && !s.later ? t.init : t.kind == S::Expr ? t.e : nullptr;
            bool itself = false;
            if (e && e->kind == X::Assign && e->op.empty() && is_local(e->a[0], v)) {
                each_expr(e->a[1], [&](const E& x) { itself = itself || x->var == v; });
                if (!itself) {
                    t.declares = true;
                    continue;
                }
            }
            t.before.push_back(v);
        }
    }

    /// A lambda's own variables are declared in it.
    void declare_lambdas(List& body) {
        std::vector<List*> bodies;
        const auto collect = [&](const auto& self, const E& e) -> void {
            if (!e) {
                return;
            }
            if (e->kind == X::Lambda) {
                bodies.push_back(e->body.get());
                return;
            }
            for (const E& x : e->a) {
                self(self, x);
            }
            if (e->body) {
                for (Stmt& s : *e->body) {
                    self(self, s.e);
                }
            }
        };
        const auto walk = [&](const auto& self, List& list) -> void {
            for (Stmt& s : list) {
                collect(collect, s.init);
                collect(collect, s.e);
                collect(collect, s.second);
                self(self, s.body);
                for (Case& k : s.cases) {
                    self(self, k.body);
                }
                for (Catch& k : s.catches) {
                    self(self, k.body);
                }
                self(self, s.other);
            }
        };
        walk(walk, body);
        for (List* l : bodies) {
            const Deeper deeper(budget);
            declare(*l);
            each_expr(*l, [&](const E& e) {
                if (e->var) {
                    in_lambda_.insert(e->var.get());
                }
            });
        }
    }
    std::set<const Var*> in_lambda_;

    std::string wanted_name(const Var& v) {
        if (!v.name.empty()) {
            const std::string n = clean(v.name);
            return is_keyword(n) ? n + "_" : n;
        }
        if (v.type.size() == 1) {
            switch (v.type[0]) {
                case 'Z': return "flag";
                case 'C': return "c";
                case 'J': return "l";
                case 'F': return "f";
                case 'D': return "d";
                case 'B': return "b";
                default: return "i";
            }
        }
        const auto kind = v.type.find_first_not_of('[');
        std::string base;
        if (kind != std::string::npos && v.type[kind] == 'L') {
            base = after_last(after_last(v.type.substr(kind + 1, v.type.size() - kind - 2), '/'), '$');
        } else if (kind != std::string::npos) {
            const char* p = primitive(v.type[kind]);
            base = p != nullptr ? p : "";
        }
        base = clean(base);
        if (kind == 0 && base == "String") {
            return "str";
        }
        if (kind == 0 && (base.ends_with("Exception") || base == "Throwable" || base.ends_with("Error"))) {
            return "e";
        }
        if (base.empty() || (base[0] >= '0' && base[0] <= '9')) {
            return "value";
        }
        if (base[0] >= 'A' && base[0] <= 'Z') {
            base[0] = static_cast<char>(base[0] - 'A' + 'a');
        }
        if (kind > 0 && kind != std::string::npos) {
            base += "s";
        }
        return is_keyword(base) ? base + "_" : base;
    }

    void name(const V& v, std::vector<std::string>& scope) {
        const std::string base = wanted_name(*v);
        std::string n = base;
        for (int k = 2; std::find(scope.begin(), scope.end(), n) != scope.end(); ++k) {
            budget.spend(static_cast<std::int64_t>(scope.size() / 8) + 1);
            n = base + std::to_string(k);
        }
        v->name = n;
        scope.push_back(n);
        locals.insert(n);
    }

    void name_all(const E& e, std::vector<std::string>& scope) {
        if (!e) {
            return;
        }
        for (const E& x : e->a) {
            name_all(x, scope);
        }
        if (e->kind == X::Lambda) {
            const std::size_t size = scope.size();
            for (const V& p : e->params) {
                name(p, scope);
            }
            name_all(*e->body, scope);
            scope.resize(size);
        } else if (e->body) {
            for (const Stmt& s : *e->body) {
                name_all(s.e, scope);
            }
        }
    }

    void name_all(const List& list, std::vector<std::string>& scope) {
        const Deeper deeper(budget);
        const std::size_t size = scope.size();
        for (const Stmt& s : list) {
            for (const V& v : s.before) {
                name(v, scope);
            }
            const std::size_t inner_size = scope.size();
            const bool loop_variable = s.kind == S::Loop && s.declares;
            if (loop_variable) {
                name(s.init->a[0]->var, scope);
            }
            name_all(s.init, scope);
            if (s.kind == S::Expr && s.declares) {
                name(s.e->a[0]->var, scope);
                name_all(s.e, scope);
                continue;
            }
            name_all(s.e, scope);
            name_all(s.second, scope);
            if (s.var) {
                name(s.var, scope);
            }
            name_all(s.body, scope);
            scope.resize(inner_size);
            for (const Case& k : s.cases) {
                name_all(k.body, scope);
            }
            for (const Catch& k : s.catches) {
                name(k.var, scope);
                name_all(k.body, scope);
                scope.resize(inner_size);
            }
            name_all(s.other, scope);
        }
        scope.resize(size);
    }

    // ---- annotations ----

    std::string element_value(Reader& in, int depth) {
        budget.spend();
        if (depth > 20) {
            throw BadClass("an annotation is nested too deeply");
        }
        const char tag = static_cast<char>(in.u1());
        if (tag == 'e') {
            const std::string type = type_text(c.utf8(in.u2()));
            return type + "." + clean(c.utf8(in.u2()));
        }
        if (tag == 'c') {
            return type_text(c.utf8(in.u2())) + ".class";
        }
        if (tag == '@') {
            return annotation(in, depth + 1);
        }
        if (tag == '[') {
            std::string s = "{";
            for (int n = in.u2(), i = 0; i < n; ++i) {
                s += (i > 0 ? ", " : "") + element_value(in, depth + 1);
            }
            return s + "}";
        }
        const Constant& k = c.any(in.u2());
        if (tag == 's') {
            return quoted(k.text);
        }
        Expr e;
        e.kind = X::Number;
        e.type = std::string(1, tag);
        e.number = k.number;
        e.real = k.real;
        std::string s;
        put_number(s, e, e.type);
        return s;
    }

    std::string annotation(Reader& in, int depth) {
        std::string s = "@" + type_text(c.utf8(in.u2()));
        const int n = in.u2();
        for (int i = 0; i < n; ++i) {
            const std::string key = clean(c.utf8(in.u2()));
            const std::string value = element_value(in, depth);
            s += (i > 0 ? ", " : "(") + (n == 1 && key == "value" ? value : key + " = " + value);
        }
        return n > 0 ? s + ")" : s;
    }

    void annotations(const std::vector<Attribute>& attributes) {
        for (const char* name : {"RuntimeVisibleAnnotations", "RuntimeInvisibleAnnotations"}) {
            if (const Attribute* a = find(attributes, name)) {
                try {
                    Reader in(a->data);
                    for (int n = in.u2(); n > 0; --n) {
                        line(annotation(in, 0));
                    }
                } catch (const BadClass&) {
                    line("// an annotation here is damaged");
                }
            }
        }
    }

    // ---- members ----

    static std::string modifiers(int access, bool method) {
        std::string s;
        const auto add = [&](int bit, const char* word) {
            if ((access & bit) != 0) {
                s += word;
                s += ' ';
            }
        };
        add(AccPublic, "public");
        add(AccProtected, "protected");
        add(AccPrivate, "private");
        add(AccAbstract, "abstract");
        add(AccStatic, "static");
        add(AccFinal, "final");
        if (method) {
            add(AccSynchronized, "synchronized");
            add(AccNative, "native");
        } else {
            add(AccVolatile, "volatile");
            add(AccTransient, "transient");
        }
        return s;
    }

    struct Written {
        const Member* member = nullptr;
        Method method;
        std::string failed;  // why it shows as bytecode
        bool hidden = false;
    };

    Written translate(const Member& m) {
        Written w;
        w.member = &m;
        if (find(m.attributes, "Code") == nullptr) {
            return w;
        }
        const std::int64_t before = budget.work;
        budget.work = std::min<std::int64_t>(before, 12'000'000);  // one method can't use up the others' share
        const std::int64_t given = budget.work;
        budget.depth = 0;
        budget.lambdas.clear();
        try {
            w.method = decompile_method(c, m, budget);
            in_lambda_.clear();
            declare(w.method.body);
        } catch (const std::runtime_error& e) {
            w.failed = e.what();
            w.method = Method();
        }
        budget.depth = 0;
        budget.work = before - std::max<std::int64_t>(0, given - std::max<std::int64_t>(0, budget.work));
        return w;
    }

    bool is_enum() const { return (c.access & AccEnum) != 0 && c.super == "java/lang/Enum"; }
    bool is_record() const { return c.super == "java/lang/Record"; }

    static bool is_field_store(const Stmt& s, bool is_static, const std::string& owner) {
        return s.kind == S::Expr && s.e->kind == X::Assign && s.e->op.empty() && s.e->a[0]->kind == X::Field &&
               s.e->a[0]->flag == is_static && s.e->a[0]->owner == owner &&
               (is_static || s.e->a[0]->a[0]->kind == X::This);
    }

    static bool uses_variables(const E& e) {
        bool any = false;
        each_expr(e, [&](const E& x) { any = any || x->kind == X::Local; });
        return any;
    }

    /// An initializer that can stand at the field: it uses no parameter or variable (a lambda's own are fine).
    static bool stands_alone(const E& e) {
        bool lambda = false;
        each_expr(e, [&](const E& x) { lambda = lambda || x->kind == X::Lambda; });
        return !lambda && !uses_variables(e);
    }

    std::vector<Written> methods;
    std::map<std::string, std::string> initial;  // field -> what it starts with, as text
    std::vector<std::string> constants;          // an enum's

    std::string value_text(const E& e, const std::string& want) {
        ++indent;
        std::vector<std::string> scope;
        locals.clear();
        name_all(e, scope);
        std::string s = operand(e, PAssign, want);
        --indent;
        return s;
    }

    /// static { X = ...; } at its start: the fields' own values; an enum's constants.
    void static_values() {
        for (Written& w : methods) {
            if (w.member->name != "<clinit>" || !w.failed.empty()) {
                continue;
            }
            List& body = w.method.body;
            std::size_t n = 0;
            std::size_t field = 0;
            for (; n < body.size() && is_field_store(body[n], true, c.name); ++n) {
                const E& place = body[n].e->a[0];
                const E& value = body[n].e->a[1];
                if (place->name == "$assertionsDisabled" || (is_enum() && place->name == "$VALUES")) {
                    continue;
                }
                const auto at = std::find_if(c.fields.begin() + static_cast<std::ptrdiff_t>(field), c.fields.end(),
                                             [&](const Member& f) { return f.name == place->name && f.desc == place->type; });
                if (at == c.fields.end() || !stands_alone(value) || initial.count(place->name) != 0) {
                    break;  // values must keep the fields' order
                }
                if ((at->access & AccEnum) != 0 && value->kind == X::New && value->a.size() >= 2) {
                    std::string s = clean(place->name);
                    const std::string args = arguments(*value, 0, value->desc, 2);
                    s += args == "()" ? "" : args;
                    s += value->owner != c.name ? " {\n        // its own members: " + clean(after_last(value->owner, '/')) + ".class\n    }" : "";
                    constants.push_back(s);
                } else {
                    initial[place->name] = value_text(value, place->type);
                }
                field = static_cast<std::size_t>(at - c.fields.begin()) + 1;
            }
            body.erase(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(n));
            w.hidden = body.empty();
        }
    }

    /// What every constructor does first (after super(...)) with fields: their initial values.
    void instance_values() {
        std::vector<Written*> own_constructors;
        for (Written& w : methods) {
            if (w.member->name != "<init>") {
                continue;
            }
            if (!w.failed.empty()) {
                return;
            }
            List& b = w.method.body;
            // values a nested class gets from outside are set before super(...)
            std::erase_if(b, [&](const Stmt& s) {
                return is_field_store(s, false, c.name) && s.e->a[0]->name.starts_with("this$");
            });
            if (!b.empty() && b[0].kind == S::Expr && b[0].e->kind == X::Call && b[0].e->name == "<init>") {
                if (b[0].e->owner == c.name) {
                    continue;  // this(...): the other constructor does it
                }
            } else {
                return;
            }
            own_constructors.push_back(&w);
        }
        while (!own_constructors.empty() && !is_record()) {
            std::string name, value;
            for (Written* w : own_constructors) {
                const List& b = w->method.body;
                if (b.size() < 2 || !is_field_store(b[1], false, c.name) || !stands_alone(b[1].e->a[1])) {
                    return;
                }
                const E& place = b[1].e->a[0];
                const std::string v = value_text(b[1].e->a[1], place->type);
                if (name.empty()) {
                    name = place->name;
                    value = v;
                } else if (name != place->name || value != v) {
                    return;
                }
            }
            if (initial.count(name) != 0) {
                return;
            }
            initial[name] = value;
            for (Written* w : own_constructors) {
                w->method.body.erase(w->method.body.begin() + 1);
            }
        }
    }

    void hide_generated() {
        std::set<std::string> lambdas = inlined;
        for (Written& w : methods) {
            each_expr(w.method.body, [&](const E& e) {
                if (e->kind == X::Lambda) {
                    lambdas.insert(e->name);
                }
            });
        }
        int constructors = 0;
        for (const Written& w : methods) {
            constructors += w.member->name == "<init>" ? 1 : 0;
        }
        for (Written& w : methods) {
            const Member& m = *w.member;
            const List& b = w.method.body;
            if ((m.access & AccBridge) != 0 && (m.access & AccSynthetic) != 0) {
                w.hidden = true;
            } else if ((m.access & AccSynthetic) != 0 && m.name.starts_with("access$") && w.failed.empty()) {
                w.hidden = true;  // gives nested classes their way to a private member
            } else if ((m.access & AccSynthetic) != 0 && m.name.starts_with("lambda$")) {
                w.hidden = lambdas.count(m.name) != 0;  // written where it is used
            } else if (is_enum() && w.failed.empty() &&
                       ((m.name == "values" && m.desc == "()[L" + c.name + ";") ||
                        (m.name == "valueOf" && m.desc == "(Ljava/lang/String;)L" + c.name + ";") || m.name == "$values")) {
                w.hidden = true;
            } else if (m.name == "<init>" && w.failed.empty() && constructors == 1) {
                const bool only_super = b.empty() || (b.size() == 1 && b[0].kind == S::Expr && b[0].e->kind == X::Call &&
                                                      b[0].e->name == "<init>" && plain_super(*b[0].e));
                const std::size_t hidden_params = hidden_parameters(m);
                const int kind = AccPublic | AccProtected | AccPrivate;
                w.hidden = only_super && w.method.params.size() == hidden_params &&
                           ((m.access & kind) == (c.access & kind & AccPublic) || is_enum() || anonymous.count(c.name) != 0 ||
                            inner.count(c.name) != 0) &&
                           find(m.attributes, "RuntimeVisibleAnnotations") == nullptr;
            }
            if (is_record() && w.failed.empty()) {
                hide_record_member(w);
            }
        }
    }

    bool plain_super(const Expr& call) const {
        return call.owner != c.name && (call.a.size() == 1 || (is_enum() && call.a.size() == 3));
    }

    /// Parameters the compiler added in front: an enum constant's name and number, the object around an inner class.
    std::size_t hidden_parameters(const Member& m) const {
        if (m.name != "<init>") {
            return 0;
        }
        if (is_enum()) {
            return m.desc.starts_with("(Ljava/lang/String;I") ? 2 : 0;
        }
        return !outer.empty() && m.desc.starts_with("(L" + outer + ";") ? 1 : 0;
    }

    void hide_record_member(Written& w) {
        const Member& m = *w.member;
        const List& b = w.method.body;
        if (m.name == "toString" || m.name == "hashCode" || m.name == "equals") {
            each_expr(b, [&](const E& e) {
                w.hidden = w.hidden || (e->kind == X::Call && e->owner == "java/lang/runtime/ObjectMethods");
            });
        } else if (m.name == "<init>") {
            std::string desc = "(";
            for (const auto& f : c.fields) {
                desc += (f.access & AccStatic) == 0 ? f.desc : "";
            }
            const bool plain = std::all_of(b.begin(), b.end(), [&](const Stmt& s) {
                return (s.kind == S::Expr && s.e->kind == X::Call && s.e->name == "<init>") ||
                       (is_field_store(s, false, c.name) && s.e->a[1]->kind == X::Local && s.e->a[1]->var->parameter);
            });
            w.hidden = plain && m.desc == desc + ")V";
        } else if (b.size() == 1 && b[0].kind == S::Return && b[0].e && b[0].e->kind == X::Field &&
                   b[0].e->name == m.name && w.method.params.empty()) {
            w.hidden = true;
        }
    }

    void print_field(const Member& f) {
        annotations(f.attributes);
        std::string type;
        try {
            const std::string s = signature_of(f.attributes);
            std::size_t at = 0;
            type = s.empty() ? type_text(f.desc) : signature_type(s, at);
        } catch (const BadClass&) {
            type = type_text(f.desc);
        }
        int access = f.access;
        if ((c.access & AccInterface) != 0) {
            access &= ~(AccPublic | AccStatic | AccFinal);
        }
        std::string s = modifiers(access, false) + type + " " + clean(f.name);
        if (const auto it = initial.find(f.name); it != initial.end()) {
            s += " = " + it->second;
        } else if (const Attribute* a = find(f.attributes, "ConstantValue"); a != nullptr && (f.access & AccStatic) != 0) {
            Reader in(a->data);
            const Constant& k = c.any(in.u2());
            Expr e;
            e.kind = X::Number;
            e.type = k.tag == TagInteger ? "I" : k.tag == TagLong ? "J" : k.tag == TagFloat ? "F" : "D";
            e.number = k.number;
            e.real = k.real;
            s += " = ";
            if (k.tag == TagString) {
                s += quoted(c.utf8(k.a));
            } else {
                put_number(s, e, f.desc);
            }
        }
        line(s + ";");
    }

    std::vector<std::string> parameter_names(const Member& m, std::size_t count) const {
        std::vector<std::string> names;
        if (const Attribute* a = find(m.attributes, "MethodParameters")) {
            Reader in(a->data);
            for (int n = in.u1(); n > 0; --n) {
                const auto k = in.u2();
                names.push_back(k != 0 ? c.utf8(k) : "");
                (void)in.u2();
            }
        }
        names.resize(count);
        return names;
    }

    std::string throws_text(const Member& m) {
        std::string s;
        if (const Attribute* a = find(m.attributes, "Exceptions")) {
            Reader in(a->data);
            for (int n = in.u2(); n > 0; --n) {
                s += (s.empty() ? " throws " : ", ") + class_text(c.class_name(in.u2()));
            }
        }
        return s;
    }

    void print_method(Written& w) {
        const Member& m = *w.member;
        annotations(m.attributes);
        ++out.methods;
        const std::vector<std::string> descs = parameters(m.desc);
        std::vector<V>& params = w.method.params;
        const bool has_code = find(m.attributes, "Code") != nullptr;
        const std::vector<std::string> given = parameter_names(m, descs.size());
        if (params.size() != descs.size()) {  // abstract, native or shown as bytecode
            params.clear();
            for (const std::string& d : descs) {
                params.push_back(std::make_shared<Var>());
                params.back()->type = d;
            }
        }
        std::vector<std::string> scope;
        locals.clear();
        for (std::size_t i = 0; i < params.size(); ++i) {
            if (params[i]->name.empty()) {
                params[i]->name = given[i];
            }
            name(params[i], scope);
        }
        const std::size_t skip = hidden_parameters(m);
        // generic types, when they tell of the same parameters
        std::string type_params, result = type_text(return_type(m.desc));
        std::vector<std::string> types;
        for (std::size_t i = skip; i < descs.size(); ++i) {
            types.push_back(type_text(descs[i]));
        }
        std::string thrown = throws_text(m);
        if (const std::string s = signature_of(m.attributes); !s.empty()) {
            try {
                std::size_t at = 0;
                const std::string tp = type_parameters(s, at);
                std::vector<std::string> generic;
                if (at < s.size() && s[at] == '(') {
                    ++at;
                    while (at < s.size() && s[at] != ')') {
                        generic.push_back(signature_type(s, at));
                    }
                    ++at;
                    const std::string r = signature_type(s, at);
                    type_params = tp.empty() ? "" : tp + " ";
                    result = r;
                    if (generic.size() == types.size()) {
                        types = generic;
                    }
                }
            } catch (const BadClass&) {
            }
        }
        std::string head;
        if (m.name == "<clinit>") {
            head = "static";
        } else {
            int access = m.access;
            if ((c.access & AccInterface) != 0) {
                head = has_code && (access & (AccStatic | AccPrivate)) == 0 ? "default " : "";
                access &= ~(AccPublic | AccAbstract);
            }
            if (is_enum() && m.name == "<init>") {
                access &= ~AccPrivate;
            }
            head = modifiers(access, true) + head + type_params;
            head += m.name == "<init>" ? own : result + " " + clean(m.name);
            head += "(";
            for (std::size_t i = 0; i < types.size(); ++i) {
                std::string t = types[i];
                if ((m.access & AccVarargs) != 0 && i + 1 == types.size() && t.ends_with("[]")) {
                    t = t.substr(0, t.size() - 2) + "...";
                }
                head += (i > 0 ? ", " : "") + t + " " + clean(params[i + skip]->name);
            }
            head += ")" + thrown;
        }
        if (!has_code) {
            if (const Attribute* a = find(m.attributes, "AnnotationDefault")) {
                Reader in(a->data);
                head += " default " + element_value(in, 0);
            }
            line(head + ";");
            return;
        }
        const std::size_t start = text.size();
        const int depth = indent;
        returns = return_type(m.desc);
        if (w.failed.empty()) {
            try {
                List& b = w.method.body;
                // super() says nothing; an enum's passes its hidden name and number on
                if (m.name == "<init>" && !b.empty() && b[0].kind == S::Expr && b[0].e->kind == X::Call &&
                    b[0].e->name == "<init>" && plain_super(*b[0].e)) {
                    b.erase(b.begin());
                }
                budget.depth = 0;
                name_all(w.method.body, scope);
                block(head, b);
                return;
            } catch (const Unsupported& e) {
                w.failed = e.what();
                text.resize(std::min(start, text.size()));
                indent = depth;
            }
        }
        budget.depth = 0;
        ++out.as_bytecode;
        line(head + " {");
        ++indent;
        line("// This method can't be written as Java (" + w.failed + "). Its bytecode:");
        std::string code;
        try {
            code = bytecode_listing(c, m, 5000);
        } catch (const BadClass& e) {
            code = std::string("(") + e.what() + ")\n";
        }
        for (std::size_t at = 0; at < code.size();) {
            const std::size_t end = std::min(code.find('\n', at), code.size());
            std::string l = code.substr(at, end - at);
            std::string shown;
            for (std::size_t k = 0; k < l.size();) {
                const std::size_t from = k;
                const char32_t ch = next_char(l, k);
                escape(shown, l, from, k, ch, '\0');
            }
            line("//   " + shown);
            at = end + 1;
        }
        --indent;
        line("}");
    }

    // ---- the class ----

    /// Whether the class (next to this one) is sealed.
    bool permitted_by(const std::string& name) const {
        if (name.empty() || name == "java/lang/Object") {
            return false;
        }
        const auto bytes = sibling(name);
        try {
            return bytes && find(parse(*bytes).attributes, "PermittedSubclasses") != nullptr;
        } catch (const BadClass&) {
            return false;
        }
    }

    std::string class_head() {
        int access = c.access & ~(AccSynchronized | AccSynthetic | AccEnum | AccAnnotation);
        std::string kind = "class";
        if ((c.access & AccAnnotation) != 0) {
            kind = "@interface";
        } else if ((c.access & AccInterface) != 0) {
            kind = "interface";
        } else if (is_enum()) {
            kind = "enum";
        } else if (is_record()) {
            kind = "record";
        }
        if (kind != "class") {
            access &= ~(AccAbstract | AccFinal);
        }
        access &= AccPublic | AccFinal | AccAbstract;
        std::string params, super_text = c.super.empty() ? "" : class_text(c.super);
        std::vector<std::string> interfaces;
        for (const std::string& i : c.interfaces) {
            interfaces.push_back(class_text(i));
        }
        if (const std::string s = signature_of(c.attributes); !s.empty()) {
            try {
                std::size_t at = 0;
                const std::string tp = type_parameters(s, at);
                const std::string super_generic = signature_type(s, at);
                std::vector<std::string> generic;
                while (at < s.size()) {
                    generic.push_back(signature_type(s, at));
                }
                params = tp;
                super_text = super_generic;
                interfaces = generic;
            } catch (const BadClass&) {
            }
        }
        const Attribute* sealed = find(c.attributes, "PermittedSubclasses");
        bool open = sealed == nullptr && (c.access & AccFinal) == 0 && (kind == "class" || kind == "interface") &&
                    permitted_by(c.super);
        for (const std::string& i : c.interfaces) {
            open = open || (sealed == nullptr && (c.access & AccFinal) == 0 && kind != "enum" && permitted_by(i));
        }
        std::string head = modifiers(access, false) + (sealed != nullptr && kind != "enum" ? "sealed " : open ? "non-sealed " : "") + kind + " " + own + params;
        if (kind == "record") {
            head += "(";
            bool first = true;
            for (const Member& f : c.fields) {
                if ((f.access & AccStatic) == 0) {
                    const std::string s = signature_of(f.attributes);
                    std::size_t at = 0;
                    head += (first ? "" : ", ") + (s.empty() ? type_text(f.desc) : signature_type(s, at)) + " " + clean(f.name);
                    first = false;
                }
            }
            head += ")";
        }
        if (kind == "class" && !super_text.empty() && c.super != "java/lang/Object") {
            head += " extends " + super_text;
        }
        if (kind != "@interface") {
            for (std::size_t i = 0; i < interfaces.size(); ++i) {
                head += (i > 0 ? ", " : kind == "interface" ? " extends " : " implements ") + interfaces[i];
            }
        }
        if (sealed != nullptr && kind != "enum") {
            Reader in(sealed->data);
            for (int n = in.u2(), i = 0; i < n; ++i) {
                head += (i > 0 ? ", " : " permits ") + class_text(c.class_name(in.u2()));
            }
        }
        return head;
    }

    std::string version() const {
        if (c.major < 45) {
            return "version " + std::to_string(c.major);
        }
        return c.major < 49 ? "Java 1." + std::to_string(c.major - 44) : "Java " + std::to_string(c.major - 44);
    }

    bool stopped() const { return options.stop && options.stop(); }

    void print() {
        const auto slash = c.name.rfind('/');
        package = slash == std::string::npos ? "" : c.name.substr(0, slash);
        own = clean(after_last(c.name, '/'));
        try {
            read_inner_classes();
        } catch (const BadClass&) {
            inner.clear();
        }
        imports.emplace(own, c.name);
        for (const Member& m : c.methods) {
            if (stopped()) {
                throw Stopped();
            }
            methods.push_back(translate(m));
        }
        static_values();
        instance_values();
        hide_generated();
        annotations(c.attributes);
        line(class_head() + " {");
        ++indent;
        bool gap = false;
        for (std::size_t i = 0; i < constants.size(); ++i) {
            line(constants[i] + (i + 1 < constants.size() ? "," : ";"));
            gap = true;
        }
        if (is_enum() && constants.empty()) {
            line(";");
        }
        bool first = true;
        for (const Member& f : c.fields) {
            const bool made = (f.access & AccSynthetic) != 0;
            const bool written = ((f.access & AccEnum) != 0 && !constants.empty()) || (is_record() && (f.access & AccStatic) == 0);
            if (made || written) {
                continue;
            }
            if (first && gap) {
                text += '\n';
            }
            first = false;
            gap = true;
            print_field(f);
        }
        for (Written& w : methods) {
            if (w.hidden) {
                continue;
            }
            if (stopped()) {
                throw Stopped();
            }
            if (gap) {
                text += '\n';
            }
            gap = true;
            print_method(w);
        }
        --indent;
        line("}");
        std::string top = "// Decompiled from " + (options.file_name.empty() ? own + ".class" : shown_name(options.file_name)) + " (" + version() + ")\n";
        if (!package.empty()) {
            top += "package " + dots(package) + ";\n\n";
        }
        std::set<std::string> lines;
        for (const auto& [simple, name] : imports) {
            const auto cut = name.rfind('/');
            const std::string from = cut == std::string::npos ? "" : name.substr(0, cut);
            if (from != "java/lang" && from != package && !from.empty()) {
                lines.insert("import " + dots(name) + ";\n");
            }
        }
        for (const std::string& l : lines) {
            top += l;
        }
        out.text = top + (lines.empty() ? "" : "\n") + text;
    }

    static std::string shown_name(const std::string& s) {
        std::string r;
        for (std::size_t at = 0; at < s.size();) {
            const std::size_t from = at;
            const char32_t ch = next_char(s, at);
            escape(r, s, from, at, ch, '\0');
        }
        return r;
    }

    /// A module declaration has no code: its name, and that is what it is.
    void print_module() {
        out.text = "// Decompiled from " + shown_name(options.file_name) + " (" + version() + ")\nmodule ";
        const Attribute* a = find(c.attributes, "Module");
        if (a == nullptr) {
            throw BadClass("the module's description is missing");
        }
        const auto name_at = [&](std::size_t i) {
            const Constant& k = c.any(i);
            return dots(c.utf8(k.a));
        };
        Reader in(a->data);
        out.text += name_at(in.u2()) + " {\n";
        (void)in.u2();
        (void)in.u2();
        for (int n = in.u2(); n > 0; --n) {
            const std::string name = name_at(in.u2());
            const int flags = in.u2();
            (void)in.u2();
            if ((flags & 0x8000) == 0) {  // java.base is always there
                out.text += std::string("    requires ") + ((flags & 0x20) != 0 ? "transitive " : "") +
                            ((flags & 0x40) != 0 ? "static " : "") + name + ";\n";
            }
        }
        for (const char* word : {"exports ", "opens "}) {
            for (int n = in.u2(); n > 0; --n) {
                out.text += "    " + (word + name_at(in.u2()));
                (void)in.u2();
                for (int k = in.u2(), i = 0; i < k; ++i) {
                    out.text += (i > 0 ? ", " : " to ") + name_at(in.u2());
                }
                out.text += ";\n";
            }
        }
        for (int n = in.u2(); n > 0; --n) {
            out.text += "    uses " + dots(c.class_name(in.u2())) + ";\n";
        }
        for (int n = in.u2(); n > 0; --n) {
            out.text += "    provides " + dots(c.class_name(in.u2()));
            for (int k = in.u2(), i = 0; i < k; ++i) {
                out.text += (i > 0 ? ", " : " with ") + dots(c.class_name(in.u2()));
            }
            out.text += ";\n";
        }
        out.text += "}\n";
    }
};

}  // namespace

bool is_class_file(std::string_view extension) {
    return extension == "class";
}

bool looks_like_class(std::span<const std::uint8_t> bytes) {
    return has_magic(bytes);
}

std::optional<Decompiled> decompile(std::span<const std::uint8_t> bytes, const Options& options, std::string& why) {
    try {
        const ClassFile c = parse(bytes);
        Printer p(c, options);
        if ((c.access & AccModule) != 0) {
            p.print_module();
        } else {
            p.print();
        }
        return std::move(p.out);
    } catch (const std::runtime_error& e) {
        why = e.what();
    } catch (const Stopped&) {
        why = "stopped";
    }
    return std::nullopt;
}

}  // namespace fileem::java
