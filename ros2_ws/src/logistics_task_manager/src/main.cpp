#include <iostream>

int main() {
    static_assert(__cplusplus >= 202002L);
    std::cout << "RLP scaffold only. No ROS endpoints or hardware started.\n";
    return 0;
}
