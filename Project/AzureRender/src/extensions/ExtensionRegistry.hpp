#pragma once

// Compatibility entry point for hosts assembling multiple extension kinds.
// Editor SDK clients only need EditorExtensions.hpp.
#include "extensions/EditorExtensions.hpp"
#include "extensions/IAssetImporter.hpp"
#include "extensions/IRenderFeature.hpp"
#include "extensions/ISceneRenderer.hpp"

namespace azurerender {
using RenderFeatureRegistry = ExtensionRegistry<IRenderFeature>;
using AssetImporterRegistry = ExtensionRegistry<IAssetImporter>;
using SceneRendererRegistry = ExtensionRegistry<ISceneRenderer,SceneRendererCapabilities::kApiVersion>;
} // namespace azurerender
