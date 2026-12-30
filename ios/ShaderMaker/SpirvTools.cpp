#include "SpirvTools.h"

#include <memory>

#include "source/opt/aggressive_dead_code_elim_pass.h"
#include "source/opt/build_module.h"
#include "source/opt/scalar_replacement_pass.h"
#include "source/opt/ssa_rewrite_pass.h"
#include "spirv-tools/libspirv.hpp"

namespace via {
namespace {
spvtools::MessageConsumer into(std::string& error) {
    return [&error](spv_message_level_t, const char*, const spv_position_t&, const char* text) { error.append(text).append("\n"); };
}
}  // namespace

bool spirv_ssa(const std::uint32_t* words, std::size_t count, std::vector<std::uint32_t>& out, std::string& error) {
    using namespace spvtools;
    const std::unique_ptr<opt::IRContext> context = BuildModule(SPV_ENV_VULKAN_1_2, into(error), words, count);
    if (!context) return false;
    context->set_preserve_bindings(true);
    opt::ScalarReplacementPass scalars(0);
    opt::SSARewritePass ssa;
    opt::AggressiveDCEPass dead(true);
    bool changed = false;
    for (opt::Pass* pass : {static_cast<opt::Pass*>(&scalars), static_cast<opt::Pass*>(&ssa), static_cast<opt::Pass*>(&dead)}) {
        pass->SetMessageConsumer(into(error));
        const auto status = pass->Run(context.get());
        if (status == opt::Pass::Status::Failure) return false;
        changed |= status == opt::Pass::Status::SuccessWithChange;
    }
    if (changed) context->module()->SetIdBound(context->module()->ComputeIdBound());
    out.clear();
    context->module()->ToBinary(&out, true);
    return true;
}

bool spirv_valid(const std::uint32_t* words, std::size_t count, std::string& error) {
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_2);
    tools.SetMessageConsumer(into(error));
    spvtools::ValidatorOptions options;
    options.SetAllowOffsetTextureOperand(true);
    return tools.Validate(words, count, options);
}

}  // namespace via
