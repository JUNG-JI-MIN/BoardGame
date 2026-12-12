#pragma once

#include "Pipeline.h"
#include <array>
#include <memory>

enum class RoomPass : std::size_t { Textured, Toon, Outline, Transparent, TransparentToon, Count };

class RoomPipelines final {
public:
    explicit RoomPipelines(ID3D11Device& device);
    const GraphicsPipeline& Get(RoomPass pass) const { return *passes_[static_cast<std::size_t>(pass)]; }

private:
    std::array<std::unique_ptr<GraphicsPipeline>, static_cast<std::size_t>(RoomPass::Count)> passes_;
};
