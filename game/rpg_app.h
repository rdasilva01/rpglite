#pragma once

#include "engine/app/app.h"

namespace rpg {

class RpgApp final : public engine::App {
public:
    void tick(engine::AppContext& ctx) override;
    void render(engine::AppContext& ctx, float alpha) override;
};

}  // namespace rpg
