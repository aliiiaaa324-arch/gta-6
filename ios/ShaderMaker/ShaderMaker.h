// Makes the game's shaders on the phone, with maker.py, and the texture profile, with textures.py. Each worker is a thread with a Python
// interpreter of its own, so that they really run side by side. One that has nothing to do for a while ends and gives its memory back.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace via {

struct MadeShader {
    std::string status;  // "ok", "stopped" (no room, no memory: another try can help), else why it cannot be made (maker.py)
    std::string line;    // its line in spirv/made.jsonl
    std::string row;     // its line in metal/runs/main/manifest.tsv
    std::string error;
    bool ok() const { return status == "ok"; }
};

struct MakerStatus {
    std::string step;               // of prepare(), or "textures"; empty when neither runs
    long long done = 0, total = 0;  // of that step
    int shaders = 0, made = 0, refused = 0;
    int trying = 0, tried_made = 0, tried_refused = 0;  // those that the last prepare() gave another try: to come, made, refused again
    bool making = false;            // make_rest() is at work
    int workers = 0;
    std::string error;              // what stopped it last
};

using Stop = std::function<bool()>;  // asked by a worker many times a second; once it says true, `error` is "stopped"

// python_start() comes first. Every function can be called from any thread.
class ShaderMaker {
public:
    ShaderMaker(std::string store, int workers);
    ~ShaderMaker();  // waits for the shaders that are being made
    ShaderMaker(const ShaderMaker&) = delete;
    ShaderMaker& operator=(const ShaderMaker&) = delete;

    // Lists the shaders of the game (maker.py, prepare). Returns when it is done; on false `error` says why. `again`: those that could not
    // be made get another try, before the others.
    bool prepare(const std::string& package, const std::string& exe, const Stop& stop, std::string& error, bool again = false);
    // Makes the texture profile (textures.py, prepare), while the other workers make shaders. The same way; `pools` is how many texture
    // pools the game has, and without any there is no profile.
    bool textures(const std::string& package, const Stop& stop, int& pools, std::string& error);
    // Makes one shader before every other and returns when it is done.
    MadeShader make(const std::string& name);
    // Makes the others too, in the order of order.txt, until all are made or this is called with false.
    void make_rest(bool on);
    void limit(int workers);
    // From now on the scripts that the file `changed` names run in the place of the app's own (scripts.py, use); "": none does. Work that is
    // under way starts anew. Returns when no worker runs the scripts from before.
    void scripts(const std::string& changed);
    MakerStatus status() const;
    std::vector<std::string> refusals();  // "NAME: why (SCRIPT.py, line N)", those since the last call; prepare() tells the older ones

private:
    struct State;
    std::shared_ptr<State> state_;
};

}  // namespace via
