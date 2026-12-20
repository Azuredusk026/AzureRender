// The computed opaque specialization uses the scene light and computed SSR.
// Keep each predicate at its consumption site, including the strict mode thresholds.
#if defined(AZURE_COMPUTED_MATERIAL_VIEW) && !defined(AZURE_OPAQUE_SNAPSHOT)
#define AZURE_VIEW_SCENE_LIGHTING (azureOrdinaryOpaque ? true : (AZURE_SCENE_LIGHTING > .5))
#define AZURE_VIEW_LEGACY_LIGHTING (azureOrdinaryOpaque ? false : (AZURE_SCENE_LIGHTING < .5))
#define AZURE_VIEW_SSR_ACTIVE (azureOrdinaryOpaque ? true : (camera.screenReflectionTrace.x > .5))
#define AZURE_VIEW_SSR_COMPUTED (azureOrdinaryOpaque ? true : (camera.screenReflectionTrace.x > 1.5))
#else
#define AZURE_VIEW_SCENE_LIGHTING (AZURE_SCENE_LIGHTING > .5)
#define AZURE_VIEW_LEGACY_LIGHTING (AZURE_SCENE_LIGHTING < .5)
#define AZURE_VIEW_SSR_ACTIVE (camera.screenReflectionTrace.x > .5)
#define AZURE_VIEW_SSR_COMPUTED (camera.screenReflectionTrace.x > 1.5)
#endif
