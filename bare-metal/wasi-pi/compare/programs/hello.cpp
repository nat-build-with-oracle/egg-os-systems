// An ordinary C++ program: streams, strings, a map
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
int main()
{
    std::map<std::string, int> count;
    std::istringstream in("the egg the board the light and the egg");
    for (std::string w; in >> w; ) count[w]++;
    for (const auto &[w, n] : count) std::cout << "c++ " << w << ' ' << n << '\n';
    std::cout << "c++ " << std::setprecision(10) << 1 / 3.0 << std::endl;
}
