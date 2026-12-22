#include <stdio.h>
#include <X11/Xlib.h>
#include <GL/gl.h>
#include <linux/types.h>
#include <pthread.h>
#include <math.h>
int main(int argc, char **argv) {
    if (argc > 1) {
        Display *display = XOpenDisplay(argv[1]);
        if (display) {
            glClear(GL_COLOR_BUFFER_BIT);
            XCloseDisplay(display);
        }
    }
    fprintf(stderr, "Linux sysroot, sqrt(argc) = %.1f\n", sqrt((double)argc));
    return 0;
}
