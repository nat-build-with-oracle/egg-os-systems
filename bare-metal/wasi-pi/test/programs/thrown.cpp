// Exceptions as C++ has them: from its library, one of our own, with something to clean up on the way, and one that is thrown again
// with: -fwasm-exceptions -mllvm -wasm-use-legacy-eh=false -lunwind
#include <cstdio>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
struct Empty : std::runtime_error { using std::runtime_error::runtime_error; };
struct Goes { const char *what; ~Goes() { std::printf("%s goes\n", what); } };
static int ask(const std::map<std::string, int> &m, const char *k) { Goes g{k}; return m.at(k); }
static int first(const std::string &s) { auto p = std::make_unique<std::string>(s); if (p->empty()) throw Empty("nothing in it"); return (*p)[0]; }
static int again(const std::string &s) { try { return first(s); } catch (const std::exception &) { std::puts("once more"); throw; } }
int main()
{
    std::map<std::string, int> m{{"a", 1}, {"b", 2}};
    for (const char *k : {"a", "x", "b"}) try { std::printf("%s = %d\n", k, ask(m, k)); } catch (const std::out_of_range &) { std::printf("no %s\n", k); }
    for (const char *s : {"12", "pear", "99999999999999"})
        try { std::printf("number %d\n", std::stoi(s)); }
        catch (const std::invalid_argument &) { std::printf("no number: %s\n", s); }
        catch (const std::out_of_range &) { std::printf("too large: %s\n", s); }
    try { std::printf("%d\n", again("A")); std::printf("%d\n", again("")); } catch (const Empty &e) { std::printf("caught: %s\n", e.what()); }
}
