// The daslang binding's test host (tools/check_binding.py, step daslang): the generated
// module, a daslang context, and the test script's main().
//
//     test <daslang root> <test.das>
//
// It prints the script's verdict, "daslang binding test: PASS" or "...: FAIL <what>", and
// exits 0 only on PASS.

#include "daScript/daScript.h"

#include <cstdio>

using namespace das;

DECLARE_MODULE(Module_Wgf);

int main(int argc, char * argv[]) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s <daslang root> <test.das>\n", argv[0]);
        return 2;
    }
    setDasRoot(argv[1]);
    NEED_ALL_DEFAULT_MODULES;
    NEED_MODULE(Module_Wgf);
    Module::Initialize();
    int rc = 1;
    {
        TextPrinter tout;
        ModuleGroup group;
        auto access = make_smart<FsFileAccess>();
        auto program = compileDaScript(argv[2], access, tout, group);
        if (program->failed()) {
            for (auto & err : program->errors) {
                tout << reportError(err.at, err.what, err.extra, err.fixme, err.cerr);
            }
            tout << "daslang binding test: FAIL the test didn't compile\n";
        } else {
            Context ctx(program->getContextStackSize());
            if (!simulateProgram(program, ctx, tout)) {
                tout << "daslang binding test: FAIL the test didn't simulate\n";
            } else if (auto fn = ctx.findFunction("main")) {
                vec4f ret = ctx.evalWithCatch(fn, nullptr);
                if (auto ex = ctx.getException()) {
                    tout << "daslang binding test: FAIL " << ex << "\n";
                } else {
                    rc = cast<bool>::to(ret) ? 0 : 1;
                }
            } else {
                tout << "daslang binding test: FAIL the test has no main\n";
            }
        }
    }
    Module::Shutdown();
    return rc;
}
