#include "Modules/ModuleManager.h"

// ThalassaEngine has no module-startup/shutdown logic of its own — it
// exists purely to link the prebuilt Thalassa libraries and expose their
// headers (see ThalassaEngine.Build.cs). FDefaultModuleImpl is UE5's
// standard "this module doesn't need custom IModuleInterface::StartupModule/
// ShutdownModule behavior" implementation.
IMPLEMENT_MODULE(FDefaultModuleImpl, ThalassaEngine)
