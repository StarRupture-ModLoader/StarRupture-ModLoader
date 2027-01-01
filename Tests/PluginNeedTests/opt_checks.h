// Shared checks for the optional-member accessors of plugins\plugin_interface.h. A source file sets
// PLUGIN_NEEDS_INTERFACE and PLUGIN_OPTIONAL_INTERFACE (or neither) and includes this header; each
// accessor must exist exactly when PLUGIN_OPTIONAL_INTERFACE is at least the level of its member.
#pragma once

#include "plugins/plugin_interface.h"

#define OPT PLUGIN_OPTIONAL_INTERFACE

// Inside a template, so a missing function makes the requirement false and not a hard error.
template<class T> concept HasOptImages      = requires(const T* t) { PluginOptImages(t); };
template<class T> concept HasOptDrawTris    = requires(const T* t) { PluginOptDL_AddTexturedTriangles(t); };
template<class T> concept HasOptHostRules   = requires(const T* t) { PluginOptHostRules(t); };
template<class T> concept HasOptRegistry    = requires(const T* t) { PluginOptRegistry(t); };
template<class T> concept HasOptServerAddr  = requires(const T* t) { PluginOptServerAddress(t); };
template<class T> concept HasOptRulesState  = requires(const T* t) { PluginOptHostRulesState(t); };
template<class T> concept HasOptHostDenied  = requires(const T* t) { PluginOptHostDenied(t); };
template<class T> concept HasOptSendToServer = requires(const T* t) { PluginOptSendToServerPlugin(t); };
template<class T> concept HasOptSendToClient = requires(const T* t) { PluginOptSendToClientPlugin(t); };
template<class T> concept HasOptParamBlocks = requires(const T* t) { PluginOptParamBlocks(t); };
template<class T> concept HasOptDeclareKeyUse = requires(const T* t) { PluginOptDeclareKeyUse(t); };
template<class T> concept HasOptClearDeclaredKeyUse = requires(const T* t) { PluginOptClearDeclaredKeyUse(t); };
template<class T> concept HasOptDeclareMode = requires(const T* t) { PluginOptDeclareMode(t); };
template<class T> concept HasOptSetMode = requires(const T* t) { PluginOptSetMode(t); };
template<class T> concept HasOptIsModeActive = requires(const T* t) { PluginOptIsModeActive(t); };
template<class T> concept HasOptRegisterOnModeChanged = requires(const T* t) { PluginOptRegisterOnModeChanged(t); };
template<class T> concept HasOptUnregisterOnModeChanged = requires(const T* t) { PluginOptUnregisterOnModeChanged(t); };

static_assert(HasOptImages<IPluginHooks>             == (OPT >= 77), "PluginOptImages exists from level 77");
static_assert(HasOptDrawTris<IModLoaderImGui>        == (OPT >= 78), "PluginOptDL_AddTexturedTriangles exists from level 78");
static_assert(HasOptHostRules<IPluginHooks>          == (OPT >= 79), "PluginOptHostRules exists from level 79");
static_assert(HasOptRegistry<IPluginHooks>           == (OPT >= 80), "PluginOptRegistry exists from level 80");
static_assert(HasOptServerAddr<IPluginNetworkChannel> == (OPT >= 80), "PluginOptServerAddress exists from level 80");
static_assert(HasOptRulesState<IPluginNetworkChannel> == (OPT >= 81), "PluginOptHostRulesState exists from level 81");
static_assert(HasOptHostDenied<IPluginNetworkChannel> == (OPT >= 82), "PluginOptHostDenied exists from level 82");
static_assert(HasOptSendToServer<IPluginNetworkChannel> == (OPT >= 83), "PluginOptSendToServerPlugin exists from level 83");
static_assert(HasOptSendToClient<IPluginNetworkChannel> == (OPT >= 83), "PluginOptSendToClientPlugin exists from level 83");
static_assert(HasOptParamBlocks<IPluginHooks>         == (OPT >= 84), "PluginOptParamBlocks exists from level 84");
static_assert(HasOptDeclareKeyUse<IPluginInputEvents> == (OPT >= 85), "PluginOptDeclareKeyUse exists from level 85");
static_assert(HasOptClearDeclaredKeyUse<IPluginInputEvents> == (OPT >= 85), "PluginOptClearDeclaredKeyUse exists from level 85");
static_assert(HasOptDeclareMode<IPluginInputEvents> == (OPT >= 85), "PluginOptDeclareMode exists from level 85");
static_assert(HasOptSetMode<IPluginInputEvents> == (OPT >= 85), "PluginOptSetMode exists from level 85");
static_assert(HasOptIsModeActive<IPluginInputEvents> == (OPT >= 85), "PluginOptIsModeActive exists from level 85");
static_assert(HasOptRegisterOnModeChanged<IPluginInputEvents> == (OPT >= 85), "PluginOptRegisterOnModeChanged exists from level 85");
static_assert(HasOptUnregisterOnModeChanged<IPluginInputEvents> == (OPT >= 85), "PluginOptUnregisterOnModeChanged exists from level 85");

// The offsets the accessors read, against the table as laid out in the header.
static_assert(PLUGIN_OPT_OFFSET_IMAGES                 == 192,  "Images offset");
static_assert(PLUGIN_OPT_OFFSET_ADD_TEXTURED_TRIANGLES == 2048, "DL_AddTexturedTriangles offset");
static_assert(PLUGIN_OPT_OFFSET_HOST_RULES             == 200,  "HostRules offset");
static_assert(PLUGIN_OPT_OFFSET_REGISTRY               == 208,  "Registry offset");
static_assert(PLUGIN_OPT_OFFSET_SERVER_ADDRESS         == 128,  "GetServerAddress offset");
static_assert(PLUGIN_OPT_OFFSET_HOST_RULES_STATE       == 136,  "GetHostRulesState offset");
static_assert(PLUGIN_OPT_OFFSET_HOST_DENIED            == 144,  "IsDeniedByHost offset");
static_assert(PLUGIN_OPT_OFFSET_SEND_TO_SERVER_PLUGIN  == 152,  "SendPacketToServerPlugin offset");
static_assert(PLUGIN_OPT_OFFSET_SEND_TO_CLIENT_PLUGIN  == 160,  "SendPacketToClientPlugin offset");
static_assert(PLUGIN_OPT_OFFSET_PARAM_BLOCKS           == 224,  "ParamBlocks offset");
static_assert(PLUGIN_OPT_OFFSET_DECLARE_KEY_USE        == 72,   "DeclareKeyUse offset");
static_assert(PLUGIN_OPT_OFFSET_CLEAR_DECLARED_KEY_USE == 80,   "ClearDeclaredKeyUse offset");
static_assert(PLUGIN_OPT_OFFSET_DECLARE_MODE == 88, "DeclareMode offset");
static_assert(PLUGIN_OPT_OFFSET_SET_MODE == 96, "SetMode offset");
static_assert(PLUGIN_OPT_OFFSET_IS_MODE_ACTIVE == 104, "IsModeActive offset");
static_assert(PLUGIN_OPT_OFFSET_REGISTER_MODE_CHANGED == 112, "RegisterOnModeChanged offset");
static_assert(PLUGIN_OPT_OFFSET_UNREGISTER_MODE_CHANGED == 120, "UnregisterOnModeChanged offset");

// The export macro and the level helpers are there at every level.
static_assert(sizeof(PluginHostInfo) == 8, "PluginHostInfo layout");
