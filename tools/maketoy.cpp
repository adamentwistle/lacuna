// Writes the made-up test model and a matching vocabulary of numbered words.
#include "../tests/toy.hpp"
int main(int c, char **v) {
    if (c < 3) return 2;
    Toy().write(v[1]);
    std::ofstream o(v[2], std::ios::binary);
    auto put = [&](auto x) { o.write(reinterpret_cast<const char *>(&x), 4); };
    put(int32_t(8));
    for (int i = 0; i < 300; ++i) { const auto s = " w" + std::to_string(i); put(-float(i)), put(int32_t(s.size())), o << s; }
}
