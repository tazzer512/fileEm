#pragma once
// A compiled Java class (.class, JVM specification chapter 4) as its parts: constant pool, members, attributes. Used by
// core/java_decompiler. Every read is bounded: a damaged or hostile file throws BadClass, nothing worse.

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace fileem::java {

struct BadClass : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// Big-endian reads; past the end throws.
class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : d_(data) {}
    std::uint8_t u1() { return take(1)[0]; }
    std::uint16_t u2() {
        const auto b = take(2);
        return static_cast<std::uint16_t>((b[0] << 8) | b[1]);
    }
    std::uint32_t u4() {
        const auto b = take(4);
        return (std::uint32_t{b[0]} << 24) | (std::uint32_t{b[1]} << 16) | (std::uint32_t{b[2]} << 8) | b[3];
    }
    std::span<const std::uint8_t> take(std::size_t n) {
        if (n > d_.size() - pos_) {
            throw BadClass("the file ends early");
        }
        const auto s = d_.subspan(pos_, n);
        pos_ += n;
        return s;
    }
    bool done() const { return pos_ >= d_.size(); }

private:
    std::span<const std::uint8_t> d_;
    std::size_t pos_ = 0;
};

enum Tag : std::uint8_t {
    TagUtf8 = 1, TagInteger = 3, TagFloat = 4, TagLong = 5, TagDouble = 6, TagClass = 7, TagString = 8, TagField = 9,
    TagMethod = 10, TagInterfaceMethod = 11, TagNameAndType = 12, TagMethodHandle = 15, TagMethodType = 16,
    TagDynamic = 17, TagInvokeDynamic = 18, TagModule = 19, TagPackage = 20
};

struct Constant {
    std::uint8_t tag = 0;
    std::uint16_t a = 0, b = 0;  // indexes
    std::int64_t number = 0;     // int and long
    double real = 0;             // float and double
    std::string text;            // Utf8: UTF-8 (a lone surrogate keeps its three bytes)
};

struct Attribute {
    std::string name;
    std::span<const std::uint8_t> data;  // into the file's bytes
};

struct Member {
    std::uint16_t access = 0;
    std::string name, desc;
    std::vector<Attribute> attributes;
};

/// A field or method reference.
struct Ref {
    std::string owner, name, desc;
};

enum Access : std::uint16_t {
    AccPublic = 1, AccPrivate = 2, AccProtected = 4, AccStatic = 8, AccFinal = 0x10, AccSynchronized = 0x20,
    AccBridge = 0x40, AccVolatile = 0x40, AccVarargs = 0x80, AccTransient = 0x80, AccNative = 0x100,
    AccInterface = 0x200, AccAbstract = 0x400, AccStrict = 0x800, AccSynthetic = 0x1000, AccAnnotation = 0x2000,
    AccEnum = 0x4000, AccModule = 0x8000
};

struct ClassFile {
    std::uint16_t minor = 0, major = 0, access = 0;
    std::vector<Constant> pool;
    std::string name, super;  // internal names ("java/lang/Object"); super empty for Object and modules
    std::vector<std::string> interfaces;
    std::vector<Member> fields, methods;
    std::vector<Attribute> attributes;

    /// The constant at `index`, which must have `tag`.
    const Constant& at(std::size_t index, std::uint8_t tag) const;
    const Constant& any(std::size_t index) const;
    const std::string& utf8(std::size_t index) const { return at(index, TagUtf8).text; }
    const std::string& class_name(std::size_t index) const { return utf8(at(index, TagClass).a); }
    /// A Field, Method or InterfaceMethod constant.
    Ref ref(std::size_t index) const;
    /// A NameAndType constant (owner empty).
    Ref name_and_type(std::size_t index) const;
};

const Attribute* find(const std::vector<Attribute>& attributes, std::string_view name);
/// A table of attributes, as in the class, a member or a Code attribute.
std::vector<Attribute> read_attributes(Reader& in, const ClassFile& c);

/// 0xCAFEBABE at the start.
bool has_magic(std::span<const std::uint8_t> bytes);
/// Parses the file; `bytes` must outlive the result. Throws BadClass.
ClassFile parse(std::span<const std::uint8_t> bytes);

}  // namespace fileem::java
