#pragma once
// Compiled Java classes for the preview (asked for 2026-12-22): a .class file written back as Java source. A decompiler
// of our own (core/java_class parses, core/java_code turns bytecode into statements, this prints), so no Java is needed
// to look at one. Toolkit-free and bounded: a hostile file can't do more than fail. A method whose code can't be
// written as Java shows as its bytecode in a comment, never as wrong Java.

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fileem::java {

/// The most of a class file that is read.
inline constexpr std::size_t MAX_CLASS_BYTES = 16u * 1024 * 1024;
/// The most Java text made of one.
inline constexpr std::size_t MAX_JAVA_BYTES = 8u * 1024 * 1024;

struct Options {
    std::string file_name;  // named in the first line
    /// The bytes of another class file next to this one, by its file name without folder ("Outer$1.class"): the numbers
    /// a switch on an enum uses stand there. May be empty.
    std::function<std::optional<std::vector<std::uint8_t>>(const std::string& name)> sibling;
    /// Asked between methods; true ends the work.
    std::function<bool()> stop;
};

struct Decompiled {
    std::string text;
    int methods = 0;      // written
    int as_bytecode = 0;  // of those, shown as bytecode
    bool truncated = false;
};

/// Whether the name is a class file's (extension lower case).
bool is_class_file(std::string_view extension);
/// Whether the bytes start like a compiled class.
bool looks_like_class(std::span<const std::uint8_t> bytes);
/// The class as Java source; nullopt when it is damaged (`why` says how) or the work was stopped.
std::optional<Decompiled> decompile(std::span<const std::uint8_t> bytes, const Options& options, std::string& why);

}  // namespace fileem::java
