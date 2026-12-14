#include "Component.h"

#include "AnimatorComponent.h"
#include "AudioListenerComponent.h"
#include "AudioSourceComponent.h"
#include "BoxColliderComponent.h"
#include "CameraComponent.h"
#include "CapsuleColliderComponent.h"
#include "CircleColliderComponent.h"
#include "EdgeColliderComponent.h"
#include "ParticleSystemComponent.h"
#include "PolygonColliderComponent.h"
#include "Rigidbody2DComponent.h"
#include "ScriptComponent.h"
#include "SplashScreenComponent.h"
#include "SpriteRendererComponent.h"
#include "TextComponent.h"
#include "TilemapComponent.h"
#include "TransformComponent.h"

namespace SceneEditor {

ComponentRegistry& ComponentRegistry::Get() {
    static ComponentRegistry instance;
    return instance;
}

void ComponentRegistry::Register(std::string typeName, Factory factory) {
    m_factories[std::move(typeName)] = std::move(factory);
}

std::unique_ptr<Component> ComponentRegistry::Create(const std::string& typeName) const {
    auto it = m_factories.find(typeName);
    if (it != m_factories.end()) return (it->second)();
    // M11c3 give a typed fallback (Lua-side custom types) a
    // chance before reporting "unknown". The fallback returns
    // null when it doesn't know the typeName either.
    if (m_fallback) return m_fallback(typeName);
    return nullptr;
}

bool ComponentRegistry::Has(const std::string& typeName) const {
    return m_factories.find(typeName) != m_factories.end();
}

std::vector<std::string> ComponentRegistry::TypeNames() const {
    std::vector<std::string> out;
    out.reserve(m_factories.size());
    for (const auto& [k, v] : m_factories) out.push_back(k);
    return out;
}

void RegisterBuiltinComponents() {
    auto& r = ComponentRegistry::Get();
    if (r.Has(TransformComponent::StaticTypeName())) return;  // idempotent
    r.Register(TransformComponent::StaticTypeName(),
               [] { return std::make_unique<TransformComponent>(); });
    r.Register(SpriteRendererComponent::StaticTypeName(),
               [] { return std::make_unique<SpriteRendererComponent>(); });
    r.Register(TilemapComponent::StaticTypeName(),
               [] { return std::make_unique<TilemapComponent>(); });
    r.Register(AnimatorComponent::StaticTypeName(),
               [] { return std::make_unique<AnimatorComponent>(); });
    r.Register(AudioSourceComponent::StaticTypeName(),
               [] { return std::make_unique<AudioSourceComponent>(); });
    r.Register(AudioListenerComponent::StaticTypeName(),
               [] { return std::make_unique<AudioListenerComponent>(); });
    r.Register(ScriptComponent::StaticTypeName(),
               [] { return std::make_unique<ScriptComponent>(); });
    r.Register(BoxColliderComponent::StaticTypeName(),
               [] { return std::make_unique<BoxColliderComponent>(); });
    r.Register(CircleColliderComponent::StaticTypeName(),
               [] { return std::make_unique<CircleColliderComponent>(); });
    r.Register(CapsuleColliderComponent::StaticTypeName(),
               [] { return std::make_unique<CapsuleColliderComponent>(); });
    r.Register(PolygonColliderComponent::StaticTypeName(),
               [] { return std::make_unique<PolygonColliderComponent>(); });
    r.Register(EdgeColliderComponent::StaticTypeName(),
               [] { return std::make_unique<EdgeColliderComponent>(); });
    r.Register(Rigidbody2DComponent::StaticTypeName(),
               [] { return std::make_unique<Rigidbody2DComponent>(); });
    r.Register(ParticleSystemComponent::StaticTypeName(),
               [] { return std::make_unique<ParticleSystemComponent>(); });
    r.Register(CameraComponent::StaticTypeName(),
               [] { return std::make_unique<CameraComponent>(); });
    r.Register(SplashScreenComponent::StaticTypeName(),
               [] { return std::make_unique<SplashScreenComponent>(); });
    r.Register(TextComponent::StaticTypeName(),
               [] { return std::make_unique<TextComponent>(); });
}

} // namespace SceneEditor
