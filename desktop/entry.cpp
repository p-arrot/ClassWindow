#include "shell.hpp"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
#ifdef CW_Classroom
    return runShell(instance, true);
#else
    return runShell(instance, false);
#endif
}
