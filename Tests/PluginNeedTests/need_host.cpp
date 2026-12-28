// The loader's own build: PLUGIN_INTERFACE_HOST_BUILD makes it see every member.
#define PLUGIN_INTERFACE_HOST_BUILD
#include "need_checks.h"

static_assert(PLUGIN_NEEDS_INTERFACE == PLUGIN_INTERFACE_VERSION_MAX, "the host build sees every member");

// The accessors' offsets are the real member offsets.
static_assert(PLUGIN_OPT_OFFSET_IMAGES == offsetof(IPluginHooks, Images), "Images offset");
static_assert(PLUGIN_OPT_OFFSET_ADD_TEXTURED_TRIANGLES == offsetof(IModLoaderImGui, DL_AddTexturedTriangles), "DL_AddTexturedTriangles offset");
static_assert(PLUGIN_OPT_OFFSET_HOST_RULES == offsetof(IPluginHooks, HostRules), "HostRules offset");
static_assert(PLUGIN_OPT_OFFSET_REGISTRY == offsetof(IPluginHooks, Registry), "Registry offset");
static_assert(PLUGIN_OPT_OFFSET_SERVER_ADDRESS == offsetof(IPluginNetworkChannel, GetServerAddress), "GetServerAddress offset");
static_assert(PLUGIN_OPT_OFFSET_HOST_RULES_STATE == offsetof(IPluginNetworkChannel, GetHostRulesState), "GetHostRulesState offset");
static_assert(PLUGIN_OPT_OFFSET_HOST_DENIED == offsetof(IPluginNetworkChannel, IsDeniedByHost), "IsDeniedByHost offset");
static_assert(PLUGIN_OPT_OFFSET_SEND_TO_SERVER_PLUGIN == offsetof(IPluginNetworkChannel, SendPacketToServerPlugin), "SendPacketToServerPlugin offset");
static_assert(PLUGIN_OPT_OFFSET_SEND_TO_CLIENT_PLUGIN == offsetof(IPluginNetworkChannel, SendPacketToClientPlugin), "SendPacketToClientPlugin offset");
static_assert(PLUGIN_OPT_OFFSET_PARAM_BLOCKS == offsetof(IPluginHooks, ParamBlocks), "ParamBlocks offset");
static_assert(PLUGIN_OPT_OFFSET_DECLARE_KEY_USE == offsetof(IPluginInputEvents, DeclareKeyUse), "DeclareKeyUse offset");
static_assert(PLUGIN_OPT_OFFSET_CLEAR_DECLARED_KEY_USE == offsetof(IPluginInputEvents, ClearDeclaredKeyUse), "ClearDeclaredKeyUse offset");
static_assert(PLUGIN_OPT_OFFSET_DECLARE_MODE == offsetof(IPluginInputEvents, DeclareMode), "DeclareMode offset");
static_assert(PLUGIN_OPT_OFFSET_SET_MODE == offsetof(IPluginInputEvents, SetMode), "SetMode offset");
static_assert(PLUGIN_OPT_OFFSET_IS_MODE_ACTIVE == offsetof(IPluginInputEvents, IsModeActive), "IsModeActive offset");
static_assert(PLUGIN_OPT_OFFSET_REGISTER_MODE_CHANGED == offsetof(IPluginInputEvents, RegisterOnModeChanged), "RegisterOnModeChanged offset");
static_assert(PLUGIN_OPT_OFFSET_UNREGISTER_MODE_CHANGED == offsetof(IPluginInputEvents, UnregisterOnModeChanged), "UnregisterOnModeChanged offset");
static_assert(PLUGIN_OPT_OFFSET_DECLARE_FULL_TAKEOVER == offsetof(IPluginInputEvents, DeclareFullTakeover), "DeclareFullTakeover offset");
static_assert(PLUGIN_OPT_OFFSET_DECLARE_SHARED_KEY == offsetof(IPluginInputEvents, DeclareSharedKey), "DeclareSharedKey offset");
static_assert(PLUGIN_OPT_OFFSET_IS_KEY_INPUT_LIVE == offsetof(IPluginInputEvents, IsKeyInputLive), "IsKeyInputLive offset");
static_assert(PLUGIN_OPTIONAL_INTERFACE == PLUGIN_INTERFACE_VERSION_MAX, "the host build has every accessor");
#include "opt_checks.h"
