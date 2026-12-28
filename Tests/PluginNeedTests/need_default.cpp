// A plugin that sets nothing gets PLUGIN_INTERFACE_BASELINE (75). Every member added
// after 75 must be absent from its view, so a call to one is a compile error and not
// a read past an older loader's table.
#include "need_checks.h"

static_assert(PLUGIN_NEEDS_INTERFACE == 75, "the default level is 75");
static_assert(PLUGIN_NEEDS_INTERFACE == PLUGIN_INTERFACE_BASELINE, "the default level is the baseline");
static_assert(PLUGIN_DECLARED_INTERFACE == 75, "a plugin that sets nothing declares 75");

// Inside a template, so a missing member makes the requirement false and not a hard error.
template<class T> concept HasImages = requires(T t) { t.Images; };
template<class T> concept HasHostRules = requires(T t) { t.HostRules; };
template<class T> concept HasRegistry = requires(T t) { t.Registry; };
template<class T> concept HasDrawTriangles = requires(T t) { t.DL_AddTexturedTriangles; };
template<class T> concept HasServerAddress = requires(T t) { t.GetServerAddress; };
template<class T> concept HasHostRulesState = requires(T t) { t.GetHostRulesState; };
template<class T> concept HasIsDeniedByHost = requires(T t) { t.IsDeniedByHost; };
template<class T> concept HasSendToServerPlugin = requires(T t) { t.SendPacketToServerPlugin; };
template<class T> concept HasSendToClientPlugin = requires(T t) { t.SendPacketToClientPlugin; };
template<class T> concept HasDeclareKeyUse = requires(T t) { t.DeclareKeyUse; };
template<class T> concept HasClearDeclaredKeyUse = requires(T t) { t.ClearDeclaredKeyUse; };
template<class T> concept HasDeclareMode = requires(T t) { t.DeclareMode; };
template<class T> concept HasSetMode = requires(T t) { t.SetMode; };
template<class T> concept HasIsModeActive = requires(T t) { t.IsModeActive; };
template<class T> concept HasRegisterOnModeChanged = requires(T t) { t.RegisterOnModeChanged; };
template<class T> concept HasUnregisterOnModeChanged = requires(T t) { t.UnregisterOnModeChanged; };

static_assert(!HasImages<IPluginHooks>,                 "Images (v77) is hidden at the default level");
static_assert(!HasHostRules<IPluginHooks>,              "HostRules (v79) is hidden at the default level");
static_assert(!HasRegistry<IPluginHooks>,               "Registry (v80) is hidden at the default level");
static_assert(!HasDrawTriangles<IModLoaderImGui>,       "DL_AddTexturedTriangles (v78) is hidden at the default level");
static_assert(!HasServerAddress<IPluginNetworkChannel>, "GetServerAddress (v80) is hidden at the default level");
static_assert(!HasHostRulesState<IPluginNetworkChannel>, "GetHostRulesState (v81) is hidden at the default level");
static_assert(!HasIsDeniedByHost<IPluginNetworkChannel>, "IsDeniedByHost (v82) is hidden at the default level");
static_assert(!HasSendToServerPlugin<IPluginNetworkChannel>, "SendPacketToServerPlugin (v83) is hidden at the default level");
static_assert(!HasSendToClientPlugin<IPluginNetworkChannel>, "SendPacketToClientPlugin (v83) is hidden at the default level");
static_assert(!HasDeclareKeyUse<IPluginInputEvents>,      "DeclareKeyUse (v85) is hidden at the default level");
static_assert(!HasClearDeclaredKeyUse<IPluginInputEvents>, "ClearDeclaredKeyUse (v85) is hidden at the default level");
static_assert(!HasDeclareMode<IPluginInputEvents>, "DeclareMode (v85) is hidden at the default level");
static_assert(!HasSetMode<IPluginInputEvents>, "SetMode (v85) is hidden at the default level");
static_assert(!HasIsModeActive<IPluginInputEvents>, "IsModeActive (v85) is hidden at the default level");
static_assert(!HasRegisterOnModeChanged<IPluginInputEvents>, "RegisterOnModeChanged (v85) is hidden at the default level");
static_assert(!HasUnregisterOnModeChanged<IPluginInputEvents>, "UnregisterOnModeChanged (v85) is hidden at the default level");
