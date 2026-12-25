#pragma once
#include <string>
#include <functional>

namespace rbxexec {

struct Sandbox {
    struct Impl;
    Impl* impl = nullptr;

    Sandbox();
    ~Sandbox();
    Sandbox(const Sandbox&) = delete;
    Sandbox& operator=(const Sandbox&) = delete;

    using OutputFn = std::function<void(const std::string&)>;
    void setOutput(OutputFn fn);

    // Compiles and runs Luau source in the executor environment.
    // Returns true on success; on failure returns false and fills errorOut.
    bool run(const std::string& source, const std::string& chunkName, std::string& errorOut);

    void reset();
    void* state();
};

}
