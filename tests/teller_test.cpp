#include "teller.hpp"
#include <gtest/gtest.h>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <filesystem>
using namespace lacuna;
// These run on the real model, and are skipped when it has not been fetched.
struct Story : testing::Test {
    std::shared_ptr<const Model> m; std::shared_ptr<const Tokenizer> k;
    void SetUp() override {
        const std::string dir = LACUNA_DATA; std::string e;
        if (!std::filesystem::exists(dir + "/stories15M.bin")) GTEST_SKIP() << "no model";
        m = Model::load(dir + "/stories15M.bin", e); ASSERT_TRUE(m) << e;
        k = Tokenizer::load(dir + "/tokenizer.bin", m->cfg.vocab, e); ASSERT_TRUE(k) << e;
    }
    static std::string text(const Teller &t) { std::string s; for (auto &w : t.words()) { for (int i = 0; i < w.breaks; ++i) s += "/"; s += w.text + (w.altered ? "{" + w.intact + "}" : "") + " "; } return s; }
};
TEST_F(Story, HasThirtySixHeads) { EXPECT_EQ(m->cfg.totalHeads(), kKeys); }
TEST_F(Story, GreedyIsKnownText) {
    Mind mind(m); Touch none(m->cfg); std::string s; int t = 1;
    for (int p = 0; p < 30; ++p) { int n = Sampler{1, 0}.pick(mind.step(t, p, none), p); s += k->decode(t, n); t = n; }
    EXPECT_EQ(s.rfind("Once upon a time, there was a little girl named Lily. She loved to play outside in the", 0), 0u) << s;
}
TEST_F(Story, HoldGoesWrongReplaysAndRewinds) {
    Teller a(m, k); a.begin(7, "Once upon a time");
    EXPECT_EQ(a.words().size(), 4u);
    for (int i = 0; i < 30; ++i) ASSERT_TRUE(a.next(0));
    const auto calm = text(a); const auto before = a.take();
    EXPECT_EQ(calm.find('{'), std::string::npos);
    for (int i = 0; i < 16; ++i) a.next(1ull << 14 | 1ull << 5);
    EXPECT_NE(text(a).find('{'), std::string::npos);
    float pull = 0;
    for (const Word &w : a.words()) {
        EXPECT_LE(w.first, w.last); EXPECT_TRUE(w.strain >= 0 && w.strain <= 1); EXPECT_EQ(w.pressed != 0, w.strain > 0);
        if (w.altered) { EXPECT_NE(w.pressed, 0u); }
        pull = std::max(pull, w.strain);
    }
    EXPECT_GT(pull, .3f); EXPECT_GT(a.words().back().first, 30);
    for (int i = 0; i < 12; ++i) a.next(0);
    std::cout << text(a) << "\n";
    std::string e; auto t = Take::parse(a.take().save(), m->cfg.vocab, m->cfg.context, e); ASSERT_TRUE(t) << e;
    EXPECT_EQ(*t, a.take());
    Teller b(m, k); b.begin(*t); while (b.replaying()) b.next(0);
    EXPECT_EQ(b.words(), a.words());
    ASSERT_TRUE(a.rewind()); EXPECT_EQ(text(a), calm); EXPECT_EQ(a.take(), before); EXPECT_FALSE(a.rewind());
    // After a rewind the story carries on exactly as if no key had been touched.
    Teller c(m, k); c.begin(7, "Once upon a time"); for (int i = 0; i < 60; ++i) c.next(0);
    for (int i = 0; i < 30; ++i) a.next(0);
    EXPECT_EQ(a.words(), c.words());
}
TEST_F(Story, EndsAndAnswersWhoSaidIt) {
    Teller a(m, k); a.begin(3, ""); while (a.next(0)) {}
    EXPECT_TRUE(a.over()); EXPECT_FALSE(a.next(0)); EXPECT_GT(a.words().size(), 60u);
    auto who = a.ask(a.words()[20]); EXPECT_GT(*std::max_element(who.begin(), who.end()), 0.f);
    EXPECT_EQ(who, a.ask(a.words()[20]));
    a.begin(3, std::string(9000, 'x')); EXPECT_FALSE(a.over()); EXPECT_TRUE(a.next(0));
    a.begin(3, "Zoë said \"héllo\"\n\nto 日本"); EXPECT_TRUE(a.next(0)); std::cout << text(a) << "\n";
}
TEST(Take, RefusesNonsense) {
    std::string e;
    const std::string head = "lacuna take 1\nseed 1\nopening 0\n";
    EXPECT_TRUE(Take::parse(head + "keys 0 5 6\nkeys fffffffff 9\nend\n", 100, 50, e));
    for (std::string s : {std::string{}, std::string("hello"), head, head + "keys 0 5", head + "keys zz 5\nend", head + "keys 1000000000 5\nend",
                          head + "keys 0 1\nend", head + "keys 0 100\nend", head + "keys 0 -5\nend", std::string("lacuna take 1\nseed 1\nopening 9\nkeys 0 5\nend"),
                          std::string("lacuna take 1\nseed x\nopening 0\nend")}) { e.clear(); EXPECT_FALSE(Take::parse(s, 100, 50, e)) << s; EXPECT_FALSE(e.empty()); }
    std::string longOne = head + "keys 0"; for (int i = 0; i < 60; ++i) longOne += " 5";
    EXPECT_FALSE(Take::parse(longOne + "\nend", 100, 50, e));
}
TEST(Text, RepairsBrokenBytes) { EXPECT_EQ(validUtf8("a\xED\xA0\x80z"), "a···z"); EXPECT_EQ(validUtf8("é日"), "é日"); EXPECT_EQ(validUtf8("\xE6\x97"), "··"); }
