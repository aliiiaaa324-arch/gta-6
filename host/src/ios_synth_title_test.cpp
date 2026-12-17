// End-to-end test of the engine's iOS entry path with a synthetic title (tools/ios/make_synthetic_title.py): a tiny PE32+
// that is not a game. The test writes it into a temporary package directory and runs the host the way the app does
// (gta6rt_host_main on a thread with an 8 MiB stack), so the loader maps it, binds its imports to the shims (KERNEL32, and one
// D3D12 export whose result is a COM object the guest calls through a vtable of guest-callable thunks), FEXCore translates its
// x86-64 code, the shim thunks run, and ExitProcess ends the process. Exit code 0 means every step passed; a non-zero code is the
// number of the step that failed (see make_synthetic_title.py).
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ios_synth_title.inc"

int gta6rt_host_main(int argc, char** argv);

namespace {

bool mkdirs(const std::string& path) {
    for (size_t i = 1; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '/') {
            const std::string p = path.substr(0, i);
            if (mkdir(p.c_str(), 0755) != 0 && access(p.c_str(), F_OK) != 0) return false;
        }
    return true;
}

struct Job {
    std::vector<std::string> args;
    int rc = -1;
};

void* run(void* p) {
    auto* job = static_cast<Job*>(p);
    std::vector<char*> argv;
    for (auto& a : job->args) argv.push_back(a.data());
    argv.push_back(nullptr);
    job->rc = gta6rt_host_main(static_cast<int>(job->args.size()), argv.data());
    return nullptr;
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    const char* tmp = std::getenv("TMPDIR");
    const std::string base = std::string(tmp && *tmp ? tmp : "/tmp") + "/gta6rt_synth_" + std::to_string(getpid());
    const std::string pkg = base + "/pkg", run_dir = base + "/run";
    if (!mkdirs(pkg) || !mkdirs(run_dir)) {
        std::printf("synth_title: cannot create %s\n", base.c_str());
        return 100;
    }
    const std::string exe = pkg + "/game_scarlett_master.exe";
    FILE* f = std::fopen(exe.c_str(), "wb");
    if (!f || std::fwrite(kSyntheticTitle, 1, sizeof kSyntheticTitle, f) != sizeof kSyntheticTitle) {
        std::printf("synth_title: cannot write %s\n", exe.c_str());
        return 101;
    }
    std::fclose(f);
    std::printf("synth_title: running %s (%zu bytes)\n", exe.c_str(), sizeof kSyntheticTitle);

    Job job;
    job.args = {"gta6rt", "--no-reexec", "--hidden-window", "--hud", "off", "--seh", "dispatch", "--watchdog", "120",
                "--package", pkg, "--exe", exe, "--run-dir", run_dir};
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8u << 20);
    pthread_t th;
    if (pthread_create(&th, &attr, run, &job) != 0) return 102;
    pthread_join(th, nullptr);
    // The host normally ends the process itself from ExitProcess; reaching this line means it returned early.
    std::printf("synth_title: the host returned %d without ExitProcess\n", job.rc);
    return job.rc == 0 ? 103 : job.rc;
}
