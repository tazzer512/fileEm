#include "core/java_class.h"

#include <bit>

namespace fileem::java {

namespace {

/// "Modified UTF-8" (JVMS 4.4.7) as UTF-8: NUL is two bytes there and other planes are surrogate pairs.
std::string modified_utf8(std::span<const std::uint8_t> v) {
    std::string out;
    out.reserve(v.size());
    const auto surrogate = [&](std::size_t i, std::uint8_t low, std::uint8_t high) {
        return i + 2 < v.size() && v[i] == 0xED && v[i + 1] >= low && v[i + 1] <= high;
    };
    for (std::size_t i = 0; i < v.size();) {
        if (v[i] == 0xC0 && i + 1 < v.size() && v[i + 1] == 0x80) {
            out += '\0';
            i += 2;
        } else if (surrogate(i, 0xA0, 0xAF) && surrogate(i + 3, 0xB0, 0xBF)) {
            const std::uint32_t hi = ((v[i + 1] & 0x0Fu) << 6) | (v[i + 2] & 0x3Fu);
            const std::uint32_t lo = ((v[i + 4] & 0x0Fu) << 6) | (v[i + 5] & 0x3Fu);
            const std::uint32_t cp = 0x10000 + (hi << 10) + lo;
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
            i += 6;
        } else {
            out += static_cast<char>(v[i++]);
        }
    }
    return out;
}

std::vector<Member> read_members(Reader& in, const ClassFile& c) {
    std::vector<Member> out;
    for (int n = in.u2(); n > 0; --n) {
        Member m;
        m.access = in.u2();
        m.name = c.utf8(in.u2());
        m.desc = c.utf8(in.u2());
        m.attributes = read_attributes(in, c);
        out.push_back(std::move(m));
    }
    return out;
}

}  // namespace

const Constant& ClassFile::any(std::size_t index) const {
    if (index == 0 || index >= pool.size() || pool[index].tag == 0) {
        throw BadClass("a constant is missing");
    }
    return pool[index];
}

const Constant& ClassFile::at(std::size_t index, std::uint8_t tag) const {
    const Constant& c = any(index);
    if (c.tag != tag) {
        throw BadClass("a constant has the wrong kind");
    }
    return c;
}

Ref ClassFile::name_and_type(std::size_t index) const {
    const Constant& c = at(index, TagNameAndType);
    return {{}, utf8(c.a), utf8(c.b)};
}

Ref ClassFile::ref(std::size_t index) const {
    const Constant& c = any(index);
    if (c.tag != TagField && c.tag != TagMethod && c.tag != TagInterfaceMethod) {
        throw BadClass("a constant has the wrong kind");
    }
    Ref r = name_and_type(c.b);
    r.owner = class_name(c.a);
    return r;
}

const Attribute* find(const std::vector<Attribute>& attributes, std::string_view name) {
    for (const Attribute& a : attributes) {
        if (a.name == name) {
            return &a;
        }
    }
    return nullptr;
}

std::vector<Attribute> read_attributes(Reader& in, const ClassFile& c) {
    std::vector<Attribute> out;
    for (int n = in.u2(); n > 0; --n) {
        Attribute a;
        a.name = c.utf8(in.u2());
        const std::uint32_t size = in.u4();
        a.data = in.take(size);
        out.push_back(std::move(a));
    }
    return out;
}

bool has_magic(std::span<const std::uint8_t> b) {
    return b.size() >= 8 && b[0] == 0xCA && b[1] == 0xFE && b[2] == 0xBA && b[3] == 0xBE;
}

ClassFile parse(std::span<const std::uint8_t> bytes) {
    if (!has_magic(bytes)) {
        throw BadClass("it is not a compiled Java class");
    }
    Reader in(bytes);
    (void)in.u4();
    ClassFile c;
    c.minor = in.u2();
    c.major = in.u2();
    const std::size_t count = in.u2();
    c.pool.resize(count);
    for (std::size_t i = 1; i < count; ++i) {
        Constant& k = c.pool[i];
        k.tag = in.u1();
        switch (k.tag) {
            case TagUtf8:
                k.text = modified_utf8(in.take(in.u2()));
                break;
            case TagInteger:
                k.number = static_cast<std::int32_t>(in.u4());
                break;
            case TagFloat:
                k.real = std::bit_cast<float>(in.u4());
                break;
            case TagLong:
            case TagDouble: {
                const std::uint64_t high = in.u4();
                const std::uint64_t v = (high << 32) | in.u4();
                k.number = static_cast<std::int64_t>(v);
                k.real = std::bit_cast<double>(v);
                ++i;  // takes two places
                break;
            }
            case TagClass:
            case TagString:
            case TagMethodType:
            case TagModule:
            case TagPackage:
                k.a = in.u2();
                break;
            case TagField:
            case TagMethod:
            case TagInterfaceMethod:
            case TagNameAndType:
            case TagDynamic:
            case TagInvokeDynamic:
                k.a = in.u2();
                k.b = in.u2();
                break;
            case TagMethodHandle:
                k.a = in.u1();
                k.b = in.u2();
                break;
            default:
                throw BadClass("it holds an unknown kind of constant");
        }
    }
    c.access = in.u2();
    c.name = c.class_name(in.u2());
    if (const auto super = in.u2(); super != 0) {
        c.super = c.class_name(super);
    }
    for (int n = in.u2(); n > 0; --n) {
        c.interfaces.push_back(c.class_name(in.u2()));
    }
    c.fields = read_members(in, c);
    c.methods = read_members(in, c);
    c.attributes = read_attributes(in, c);
    return c;
}

}  // namespace fileem::java
