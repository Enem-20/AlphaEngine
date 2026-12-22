#ifdef __mips__
#ifdef __cplusplus
extern "C"
#endif
void entry(void)
{
    register int status __asm__("$4") = check();
    register int exit_syscall __asm__("$2") = 4001;
    __asm__ volatile ("syscall" : : "r"(status), "r"(exit_syscall) : "memory");
    __builtin_unreachable();
}
#else
int main(void) { return check(); }
#endif
