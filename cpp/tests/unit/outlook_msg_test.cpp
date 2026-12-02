// Outlook .msg files (C++ only): the compound file reader and the message's properties, also on damaged files.
#include <catch2/catch_test_macros.hpp>

#include "core/cfb.h"
#include "core/outlook_msg.h"
#include "fixtures.h"

using namespace fileem;

namespace {

fixtures::MsgSpec spec() {
    fixtures::MsgSpec s;
    s.subject = "Quarterly figures";
    s.from_name = "Jos\xC3\xA9 Smit";  // José
    s.from_address = "jose@example.com";
    s.to = "Ann; Bob";
    s.cc = "Carol";
    s.body = "Hello Ann,\r\n\r\nThe figures are attached.\r\n";
    s.filetime = 133500000000000000ULL;  // 2024-01-20 (UTC)
    s.attachments = {{"figures.xlsx", 2048}, {"photo.jpg", 3 * 1024 * 1024}};
    return s;
}

}  // namespace

TEST_CASE("an Outlook message gives its sender, recipients, date, subject, attachments and body", "[msg]") {
    const auto bytes = fixtures::outlook_msg(spec());
    const auto m = outlook_msg::read(bytes);
    REQUIRE(m);
    CHECK(m->subject == "Quarterly figures");
    CHECK(m->from_name == "Jos\xC3\xA9 Smit");
    CHECK(m->from_address == "jose@example.com");
    CHECK(m->to == "Ann; Bob");
    CHECK(m->cc == "Carol");
    CHECK(m->sent == 133500000000000000LL / 10000000 - 11644473600LL);
    REQUIRE(m->attachments.size() == 2);
    CHECK(m->attachments[0].name == "figures.xlsx");
    CHECK(m->attachments[0].size == 2048);
    CHECK(m->attachments[1].name == "photo.jpg");
    CHECK(m->body == "Hello Ann,\r\n\r\nThe figures are attached.\r\n");
    CHECK_FALSE(m->body_truncated);

    const std::string text = outlook_msg::to_text(*m);
    CHECK(text.starts_with("From: Jos\xC3\xA9 Smit <jose@example.com>\nTo: Ann; Bob\nCc: Carol\nDate: "));
    CHECK(text.find("Subject: Quarterly figures\n") != std::string::npos);
    CHECK(text.find("Attachments: figures.xlsx (2.00 KB), photo.jpg (3.00 MB)\n") != std::string::npos);
    CHECK(text.ends_with("Hello Ann,\n\nThe figures are attached.\n"));  // no carriage returns
}

TEST_CASE("a message body bigger than the mini stream's limit is read from the file's own sectors", "[msg]") {
    auto s = spec();
    s.body = std::string(20000, 'a') + "end";  // 40 KB as UTF-16
    const auto m = outlook_msg::read(fixtures::outlook_msg(s));
    REQUIRE(m);
    CHECK(m->body == s.body);
}

TEST_CASE("a message with only an HTML body shows it as text", "[msg]") {
    auto s = spec();
    s.body.clear();
    s.html = "<html><head><style>p{color:red}</style><title>x</title></head><body><p>Hi&nbsp;Ann,</p>"
             "<p>Figures:<br>A &amp; B</p><ul><li>one</li><li>two</li></ul><script>alert(1)</script></body></html>";
    const auto m = outlook_msg::read(fixtures::outlook_msg(s));
    REQUIRE(m);
    CHECK(m->body == "Hi Ann,\nFigures:\nA & B\n\xE2\x80\xA2 one\n\xE2\x80\xA2 two");
}

TEST_CASE("html_to_text decodes entities and ends a <header> block without dropping it", "[msg]") {
    CHECK(outlook_msg::html_to_text("<header>Top</header>caf&#233; &#x263A; &lt;x&gt; &bogus;") ==
          "Top\ncaf\xC3\xA9 \xE2\x98\xBA <x> &bogus;");
}

TEST_CASE("files that are not Outlook messages, and damaged ones, give nothing and never crash", "[msg]") {
    CHECK_FALSE(outlook_msg::read(fixtures::text("just text")));
    CHECK_FALSE(outlook_msg::read(fixtures::Bytes(4096, 0)));
    // a compound file that isn't a message (no property stream)
    CHECK_FALSE(outlook_msg::read(fixtures::compound_file({{"WordDocument", fixtures::text("x")}})));

    const auto good = fixtures::outlook_msg(spec());
    for (std::size_t len = 0; len < good.size(); len += 37) {
        const fixtures::Bytes cut(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(len));
        (void)outlook_msg::read(cut);  // whatever it finds, it must not read past the end
    }
    // every byte of the header and the FAT and directory sectors flipped in turn
    for (std::size_t at = 0; at < std::min<std::size_t>(good.size(), 512 * 4); ++at) {
        for (const std::uint8_t v : {std::uint8_t{0x00}, std::uint8_t{0xFF}, std::uint8_t{0x7F}}) {
            auto bad = good;
            bad[at] = v;
            (void)outlook_msg::read(bad);
        }
    }
    // a FAT that loops back on itself
    auto loop = good;
    const std::size_t fat = 512;  // sector 0 is the FAT
    for (int i = 0; i < 4; ++i) {
        loop[fat + 4 * 1 + i] = i == 0 ? 1 : 0;  // sector 1 points at itself
    }
    (void)outlook_msg::read(loop);
    SUCCEED();
}

TEST_CASE("the compound file finds streams in storages, without case", "[msg]") {
    const auto bytes = fixtures::compound_file(
        {{"A/one", fixtures::text("first")}, {"A/two", fixtures::Bytes(5000, 7)}, {"top", fixtures::text("t")}});
    const auto f = cfb::File::open(bytes);
    REQUIRE(f);
    const int a = f->child(0, "a");
    REQUIRE(a > 0);
    CHECK(f->entries()[static_cast<std::size_t>(a)].storage);
    const auto one = f->read(f->child(a, "ONE"));
    REQUIRE(one);
    CHECK(*one == fixtures::text("first"));
    const auto two = f->read(f->child(a, "two"));
    REQUIRE(two);
    CHECK(*two == fixtures::Bytes(5000, 7));
    CHECK(f->read(f->child(a, "two"), 10)->size() == 10);
    CHECK(f->child(0, "missing") == -1);
    CHECK_FALSE(f->read(a));  // a storage has no bytes
}
