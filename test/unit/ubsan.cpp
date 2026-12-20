#include <limits>

int main()
{
   // CTest expects UBSan to terminate this process before it returns success.
   volatile int value = std::numeric_limits< int >::max();
   value = value + 1;
   return 0;
}
