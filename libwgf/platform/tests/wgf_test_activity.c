/* An activity test's main on Android (cmake/wgf_library.cmake's wgf_test ACTIVITY): the test's
 * own main, renamed wgf_test_main as it is compiled, run on a thread of its own and waited for.
 * The activity calls main on its own thread, where Android refuses the network
 * (NetworkOnMainThreadException), and a test makes a request there itself, as a game's main
 * doesn't. */
#include <pthread.h>

int wgf_test_main(void);

static int code = 1;

static void *run(void *unused)
{
    (void)unused;
    code = wgf_test_main();
    return NULL;
}

int main(int argc, char *argv[])
{
    pthread_t thread;
    (void)argc;
    (void)argv;
    if (pthread_create(&thread, NULL, run, NULL) != 0) return 1;
    pthread_join(thread, NULL);
    return code;
}
