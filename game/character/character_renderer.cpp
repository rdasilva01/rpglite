#include "game/character/character_renderer.h"

#include <algorithm>
#include <cmath>

#include "engine/gfx/gl.h"
#include "engine/gfx/mesh_data.h"
#include "engine/math/scalar.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

constexpr int kShadowSegments = 16;

// Rotation taking +Y to `up` (the ground normal), for laying the shadow on slopes.
Mat4 alignUp(Vec3 up) {
    const Vec3 z = engine::normalize(engine::cross({1.0f, 0.0f, 0.0f}, up));
    const Vec3 x = engine::cross(up, z);
    Mat4 m;
    m.at(0, 0) = x.x, m.at(1, 0) = x.y, m.at(2, 0) = x.z;
    m.at(0, 1) = up.x, m.at(1, 1) = up.y, m.at(2, 1) = up.z;
    m.at(0, 2) = z.x, m.at(1, 2) = z.y, m.at(2, 2) = z.z;
    return m;
}

void setBones(GLint location, const BoneMatrices& bones) {
    gl::UniformMatrix4fv(location, kMaxCharacterBones, 0, bones[0].data());
}

}  // namespace

void CharacterModel::upload(const CharacterBuild& build) {
    mesh_.upload(build.mesh);
    rig_ = build.rig;
    shape_ = build.shape;
}

void CharacterModel::assign(const CharacterBuild& build) {
    mesh_.destroy();
    rig_ = build.rig;
    shape_ = build.shape;
}

void CharacterModel::clear() {
    mesh_.destroy();
    rig_ = {};
    shape_ = {};
}

Mat4 blobShadow(Vec3 p, const GroundFn& ground, float radius) {
    return blobShadow(p, ground, radius, radius, 0.0f);
}

Mat4 blobShadow(Vec3 p, const GroundFn& ground, float halfWidth, float halfLength, float yaw) {
    const float groundY = ground(p.x, p.z);
    const float e = 0.5f;
    const Vec3 normal = engine::normalize(
        Vec3{ground(p.x - e, p.z) - ground(p.x + e, p.z), 2.0f * e, ground(p.x, p.z - e) - ground(p.x, p.z + e)});
    // Shrinks while the character is in the air.
    const float height = std::max(0.0f, p.y - groundY);
    const float shrink = engine::clamp(1.0f - height * 0.25f, 0.4f, 1.0f);
    return engine::translation({p.x, groundY, p.z}) * alignUp(normal) * engine::translation({0.0f, 0.06f, 0.0f}) *
           engine::rotationY(yaw) * engine::scaling({halfWidth * shrink, 1.0f, halfLength * shrink});
}

Mat4 characterWorld(Vec3 position, float yaw) {
    return engine::translation(position) * engine::rotationY(yaw);
}

bool CharacterRenderer::load(const std::string& dir) {
    bool ok = body_.loadFiles(dir + "/character.vert", dir + "/lit.frag");
    ok = outline_.loadFiles(dir + "/character_outline.vert", dir + "/outline.frag") && ok;
    ok = shadow_.loadFiles(dir + "/unlit.vert", dir + "/unlit.frag") && ok;
    if (!body_.valid() || !outline_.valid() || !shadow_.valid()) return false;
    bodyU_ = {body_.uniform("uViewProj"), body_.uniform("uModel"), body_.uniform("uBones[0]"),
              body_.uniform("uTextures"), body_.uniform("uFlash"), body_.uniform("uFlashColor")};
    outlineU_ = {outline_.uniform("uViewProj"), outline_.uniform("uModel"), outline_.uniform("uBones[0]"),
                 outline_.uniform("uWidth"), outline_.uniform("uColor"), outline_.uniform("uEye"),
                 outline_.uniform("uBack")};
    shadowU_ = {shadow_.uniform("uViewProj"), shadow_.uniform("uModel"), shadow_.uniform("uOpacity"),
                shadow_.uniform("uFade"), shadow_.uniform("uCameraPos")};
    lighting_.lookup(body_);

    if (disc_.empty()) {
        engine::MeshData disc;  // flat, radius 1, counter-clockwise from above
        const engine::Surface black = engine::flatSurface(engine::toRgba8(color(Pal::Black)));
        for (int i = 0; i < kShadowSegments; ++i) {
            const float a0 = engine::kTwoPi * static_cast<float>(i) / kShadowSegments;
            const float a1 = engine::kTwoPi * static_cast<float>(i + 1) / kShadowSegments;
            const Vec3 p0{std::cos(a0), 0.0f, -std::sin(a0)};
            const Vec3 p1{std::cos(a1), 0.0f, -std::sin(a1)};
            disc.addQuad({0, 0, 0}, p0, p1, {0, 0, 0}, black);  // degenerate quad = one triangle
        }
        disc_.upload(disc);
    }
    return ok;
}

void CharacterRenderer::draw(std::span<const CharacterInstance> characters, const Frame& f) {
    if (characters.empty()) return;

    body_.bind();
    if (f.textures) f.textures->bind(0);
    engine::setUniform(bodyU_.textures, 0);
    engine::setUniform(bodyU_.viewProj, f.viewProj);
    engine::setUniform(bodyU_.flashColor, engine::toVec3(color(Pal::Cream)));
    if (f.lighting) lighting_.apply(*f.lighting, f.eye);
    for (const CharacterInstance& c : characters) {
        if (!c.model || c.model->empty()) continue;
        engine::setUniform(bodyU_.model, c.world);
        engine::setUniform(bodyU_.flash, c.flash);
        setBones(bodyU_.bones, c.skin);
        c.model->mesh().draw();
    }

    if (f.outlineWidth > 0.0f) {
        outline_.bind();
        engine::setUniform(outlineU_.viewProj, f.viewProj);
        engine::setUniform(outlineU_.width, f.outlineWidth);
        engine::setUniform(outlineU_.color, engine::toVec3(color(Pal::Black)));
        engine::setUniform(outlineU_.eye, f.eye);
        gl::CullFace(gl::FRONT);  // only the pushed-out back faces show, as a rim
        for (const CharacterInstance& c : characters) {
            if (!c.model || c.model->empty()) continue;
            engine::setUniform(outlineU_.model, c.world);
            engine::setUniform(outlineU_.back, c.inkBack);
            setBones(outlineU_.bones, c.skin);
            c.model->mesh().draw();
        }
        gl::CullFace(gl::BACK);
    }

    // Blob shadows: blended on top of the ground, without writing depth.
    shadow_.bind();
    engine::setUniform(shadowU_.viewProj, f.viewProj);
    engine::setUniform(shadowU_.opacity, f.shadowOpacity);
    engine::setUniform(shadowU_.fade, f.shadowFade);
    engine::setUniform(shadowU_.cameraPos, f.eye);
    gl::Enable(gl::BLEND);
    gl::BlendFunc(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);
    gl::DepthMask(0);
    gl::Disable(gl::CULL_FACE);
    for (const CharacterInstance& c : characters) {
        if (c.shadow.at(0, 0) == 0.0f && c.shadow.at(2, 2) == 0.0f) continue;
        engine::setUniform(shadowU_.model, c.shadow);
        disc_.draw();
    }
    gl::Enable(gl::CULL_FACE);
    gl::DepthMask(1);
    gl::Disable(gl::BLEND);
}

}  // namespace rpg
