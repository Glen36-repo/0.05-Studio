// Which program this is. Studio Mix Live and the Plugin Host are built from the same code, each with its own name, version, settings,
// installer and updates (CMakeLists.txt). They can both be open at once.
#pragma once

#if PLUGIN_HOST
 #define APP_VERSION HOST_VERSION
#else
 #define APP_VERSION STUDIO_VERSION
#endif

namespace app
{
#if PLUGIN_HOST
constexpr bool host = true;
constexpr auto name = "0.05 Plugin Host", settings = "0.05 PLUGIN HOST", setup = "0.05-Plugin-Host-Setup-", tag = "host-v", handOver = "0.05PluginHost";
constexpr int port = 8805;                               // and the 19 after it
#else
constexpr bool host = false;
constexpr auto name = "0.05 Studio Mix Live", settings = "0.05 STUDIO MIX", setup = "0.05-Studio-Mix-Live-Setup-", tag = "v", handOver = "0.05StudioMix";
constexpr int port = 8775;
#endif
}
