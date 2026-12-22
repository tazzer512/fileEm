// Asked for 2026-12-22: a .class file shows as Java source in the preview (core/java_decompiler). The classes in
// tests/data/java are compiled from the sources next to them (README.md there).
#include "core/java_decompiler.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>

using namespace fileem;

namespace {

using Bytes = std::vector<std::uint8_t>;

Bytes class_file(const std::string& name) {
    std::ifstream in(std::filesystem::path(FILEEM_TEST_DATA) / "java" / name, std::ios::binary);
    REQUIRE(in);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

java::Decompiled decompiled(const std::string& name) {
    std::string why;
    java::Options options;
    options.file_name = name;
    options.sibling = [](const std::string& other) -> std::optional<Bytes> {
        if (!std::filesystem::exists(std::filesystem::path(FILEEM_TEST_DATA) / "java" / other)) {
            return std::nullopt;
        }
        return class_file(other);
    };
    const auto d = java::decompile(class_file(name), options, why);
    INFO(why);
    REQUIRE(d);
    CHECK_FALSE(d->truncated);
    return *d;
}

/// The text from the line that holds `start` to the end of that method or class (the closing brace at its indent).
std::string part(const std::string& text, const std::string& start) {
    const std::size_t at = text.find(start);
    if (at == std::string::npos) {
        return "<no " + start + ">";
    }
    const std::size_t line = text.rfind('\n', at) + 1;
    const std::string indent = text.substr(line, text.find_first_not_of(' ', line) - line);
    const std::string close = "\n" + indent + "}";
    const std::size_t end = text.find(close, at);
    return end == std::string::npos ? text.substr(line) : text.substr(line, end + close.size() - line);
}

}  // namespace

TEST_CASE("a compiled class shows as Java: its header, imports, fields and generics", "[java]") {
    const java::Decompiled d = decompiled("Sample.class");
    CHECK(d.text.starts_with("// Decompiled from Sample.class (Java 25)\npackage demo;\n"));
    for (const char* line : {"import java.util.function.Function;\n",
                             "public class Sample<T extends Comparable<T>> implements Runnable {\n",
                             "    private static final int LIMIT = 10;\n",
                             "    static final String NAME = \"a\\\"b\\n\\u202e\";\n",
                             "    private final List<String> names = new ArrayList<>();\n",
                             "    private int count = 5;\n", "    void all(List<? extends T> items) {\n",
                             "        for (T t : items) {\n", "        assert !items.isEmpty() : \"empty\";\n"}) {
        INFO(line);
        CHECK(d.text.find(line) != std::string::npos);
    }
    CHECK(d.text.find("import java.lang") == std::string::npos);
    CHECK(d.methods >= 15);
    CHECK(d.as_bytecode == 0);
}

TEST_CASE("loops, breaks to a label and conditions come back as they were written", "[java]") {
    const std::string text = decompiled("Sample.class").text;
    CHECK(part(text, "int sum(") == R"(    static int sum(int[] values) {
        int total = 0;
        for (int v : values) {
            total += v;
        }
        return total;
    })");
    CHECK(part(text, "int grid(") == R"(    static int grid(int[][] g) {
        int n = 0;
        outer: for (int i = 0; i < g.length; i++) {
            for (int j = 0; j < g[i].length; j++) {
                if (g[i][j] < 0) {
                    break outer;
                }
                n++;
            }
        }
        return n;
    })");
    CHECK(text.find("return a && b ? \"both\" : a || x > 3 ? \"one\" : \"none\";") != std::string::npos);
    // !(a < b) isn't a >= b when one of them is NaN
    CHECK(part(text, "boolean unordered(").find("if (!(a < b)) {") != std::string::npos);
}

TEST_CASE("switches on strings and enums, and one inside another, keep their cases", "[java]") {
    const std::string text = decompiled("Sample.class").text;
    CHECK(part(text, "String choose(") == R"(    static String choose(String s) {
        switch (s) {
            case "a":
            case "b":
                return "ab";
            case "Aa":
                return "1";
            case "BB":
                return "2";
            default:
                return "none";
        }
    })");
    const std::string color = part(text, "int color(");
    CHECK(color.find("case RED:\n                return 1;") != std::string::npos);
    CHECK(color.find("case GREEN:\n                this.count++;\n            case BLUE:") != std::string::npos);
    // regression: the inner switch took over the place both switches lead to, and the method became bytecode
    CHECK(part(text, "int nestedSwitch(") == R"(    static int nestedSwitch(int a, int b) {
        switch (a) {
            case 1:
                return 10;
            case 2:
                switch (b) {
                    case 5:
                        return 20;
                }
            default:
                return 0;
        }
    })");
}

TEST_CASE("try with resources, several exceptions, finally and synchronized come back", "[java]") {
    const std::string text = decompiled("Sample.class").text;
    const std::string read = part(text, "String read(");
    CHECK(read.find("static String read(Reader in) throws IOException {") != std::string::npos);
    CHECK(read.find("try (BufferedReader r = new BufferedReader(in)) {") != std::string::npos);
    CHECK(read.find("while ((line = r.readLine()) != null) {") != std::string::npos);
    CHECK(read.find("addSuppressed") == std::string::npos);
    CHECK(part(text, "int guarded(") == R"(    int guarded(int x) {
        try {
            if (x == 0) {
                return 1;
            }
            x = 10 / x;
        } catch (ArithmeticException | NullPointerException e) {
            x = -1;
        } finally {
            this.count--;
        }
        return x;
    })");
    // the finally part runs on every turn of the loop, not once after it
    const std::string turn = part(text, "int everyTurn(");
    CHECK(turn.find("            } finally {\n                n++;\n            }\n        }\n        return -r;") !=
          std::string::npos);
    const std::string locked = part(text, "void locked(");
    CHECK(locked.find("synchronized (o) {\n            this.count++;\n        }") != std::string::npos);
    CHECK(locked.find("monitor") == std::string::npos);
}

TEST_CASE("lambdas, method references, enums and records are written as such", "[java]") {
    const std::string adder = part(decompiled("Sample.class").text, "adder(");
    CHECK(adder.find("this.names.forEach(System.out::println);") != std::string::npos);
    CHECK(adder.find("return x -> x.intValue() + k;") != std::string::npos);
    CHECK(decompiled("Sample.class").text.find("lambda$") == std::string::npos);
    CHECK(decompiled("Sample$Color.class").text.find("enum Color {\n    RED,\n    GREEN,\n    BLUE;\n}") !=
          std::string::npos);
    CHECK(decompiled("Pair.class").text ==
          "// Decompiled from Pair.class (Java 25)\npackage demo;\n\npublic record Pair(String left, int right) {\n"
          "    int twice() {\n        return this.right * 2;\n    }\n}\n");
}

TEST_CASE("a class without debug names, for an older Java, is written with names of its own", "[java]") {
    const java::Decompiled d = decompiled("OldSample.class");
    CHECK(d.text.starts_with("// Decompiled from OldSample.class (Java 8)\n"));
    CHECK(d.as_bytecode == 0);
    CHECK(d.text.find("static int sum(int[] ints) {") != std::string::npos);
    CHECK(d.text.find("case \"Aa\":") != std::string::npos);
    CHECK(d.text.find("try (BufferedReader") != std::string::npos);
}

TEST_CASE("the class next to it is asked for by its file name only", "[java]") {
    std::vector<std::string> asked;
    java::Options options;
    options.file_name = "Sample.class";
    options.sibling = [&](const std::string& name) -> std::optional<Bytes> {
        asked.push_back(name);
        return std::nullopt;
    };
    std::string why;
    REQUIRE(java::decompile(class_file("OldSample.class"), options, why));
    REQUIRE_FALSE(asked.empty());
    for (const std::string& name : asked) {
        INFO(name);
        CHECK(name.find('/') == std::string::npos);
        CHECK(name.ends_with(".class"));
    }
}

TEST_CASE("what isn't a compiled class, or is stopped, gives no Java", "[java]") {
    CHECK(java::is_class_file("class"));
    CHECK_FALSE(java::is_class_file("java"));
    const Bytes good = class_file("Pair.class");
    CHECK(java::looks_like_class(good));
    const std::string words = "this is a text, not a class file at all";
    const Bytes text(words.begin(), words.end());
    CHECK_FALSE(java::looks_like_class(text));
    std::string why;
    CHECK_FALSE(java::decompile(text, {}, why));
    CHECK_FALSE(why.empty());
    CHECK_FALSE(java::decompile({}, {}, why));
    java::Options stopped;
    stopped.stop = [] { return true; };
    CHECK_FALSE(java::decompile(good, stopped, why));
}

TEST_CASE("a damaged class file fails or shows what is left, and never crashes", "[java]") {
    const Bytes good = class_file("Sample.class");
    std::string why;
    for (std::size_t n = 0; n < good.size(); n += 37) {
        CHECK_FALSE(java::decompile(std::span(good).first(n), {}, why));  // cut short: always refused
    }
    std::mt19937 random(7);  // NOLINT: the same damage every time
    for (int i = 0; i < 400; ++i) {
        Bytes bad = good;
        for (int k = 0; k < 3; ++k) {
            bad[8 + random() % (bad.size() - 8)] = static_cast<std::uint8_t>(random());
        }
        (void)java::decompile(bad, {}, why);
    }
    SUCCEED();
}
