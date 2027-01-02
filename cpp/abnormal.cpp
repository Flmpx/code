#include <iostream>
#include <exception>

struct bad_hmean: public std::invalid_argument 
{
private:
    double a_, b_;
    std::string msg_;
public:
    bad_hmean(double a, double b, const std::string& msg = "invalid argument")
    : a_(a), b_(b), invalid_argument(msg)
    {}

    auto perror() const -> void 
    {
        std::cout << "hmean(" << a_ << ", " << b_ << "): ";
        std::cout << msg_ << std::endl;
    }
};

auto hmean(double a, double b) -> double 
{
    constexpr double eps = 1e-9;
    if (std::abs(a + b) <= eps) {
        throw bad_hmean(a, b);
    }

    return 2.0 * a * b / (a + b);
}

auto main() -> int
{
    double a, b;

    std::cout << "Enter a and b (q to quit): ";

    while (std::cin >> a >> b) {
        try {
            double res = hmean(a, b);
            std::cout << "hmean(" << a << ", " << b << ") = " << res << std::endl;
        } catch (const bad_hmean& bh) {
            bh.perror();
        } catch (...) {
            std::cout << "Unkown Error" << std::endl;
        }
        
        std::cout << "Enter next pair (q to quit): ";
    }

    return 0;
}