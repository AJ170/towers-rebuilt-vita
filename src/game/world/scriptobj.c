/* Script objects (ClScriptObj) and the engine side of the script VM (ClScriptVM).
 *
 * Replaces (PS2):
 *   CYoGameData::createScriptObject 0x114ee0, ClScriptObj::Init 0x2806e0,
 *   ClScriptObj::HandleMessage 0x280630, CEngineObj::CEngineObj 0x13fe20 (flag defaults),
 *   ClScriptVM::SetScriptData 0x1ce9a0, RegisterEventHandlers 0x1cf160,
 *   CallEventHandler 0x1ceba0, GetCurrentObject 0x1ceb90.
 * Not ported yet: MotionManager (+0x120), SetMaster, the remote script debugger.
 *
 * Quirk kept: event 4 (OnRecoil) falls into CallEventHandler's "unknown script msg" case,
 * which prints an error and leaves two values on the Lua stack.
 */
#include "player/second.h"
#include "world/level_heap.h"
#include "object.h"

#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "../script/lua.h"

vaddr script_state;
Obj *script_current_obj;
uint32_t script_unknown_msgs;
void (*script_event_hook)(Obj *o, int event, Msg *m);

static const char *const event_names[25] = {
    "OnTrigger", "OnSpawn", "OnDie", "OnWeaponCollide", "OnRecoil", "OnAlert", "OnUnalert",
    "OnInitAnimMachine", "OnInitBrainMachine", "OnAnimStateEnter", "OnBrainStateEnter",
    "OnObjectCollide", "OnObjectCollide", "OnObjectEnter", "OnObjectExit", "OnObjectRemained",
    "OnCinematicEnd", "OnPrepProjectile", "OnFireProjectile", "OnLandProjectile",
    "OnHideProjectile", "OnInit", "OnKillingBlow", "OnNPCDroppedOff", "OnBreakShield",
};
static const char *const anim_cb_names[3] = { "OnAnimStateEnter", "OnAnimStateExit",
                                              "OnAnimStateUpdate" };
static const char *const brain_cb_names[3] = { "OnBrainStateEnter", "OnBrainStateExit",
                                               "OnBrainStateUpdate" };

/* ---- ClScriptVM ------------------------------------------------------------------------- */

#define SCRIPT_VA   0x00010000u   /* where the snapshot image lives in game memory */
#define NILOBJ_VA   0x00001000u   /* the port's luaO_nilobject */

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

int script_set_data(const uint8_t *blob, uint32_t size)
{
    uint32_t nfix = rd32(blob);
    uint32_t len = size - 4 - 4 * nfix;
    if (!vm_base || SCRIPT_VA + len > vm_size) {
        plat_log(PLAT_LOG_ERROR, "script snapshot (%u bytes) does not fit in game memory", len);
        return -1;
    }
    vm_w32(NILOBJ_VA, LUA_TNIL);
    vm_w32(NILOBJ_VA + 4, 0);
    lua_nilobject = NILOBJ_VA;
    memcpy(vm_base + SCRIPT_VA, blob + 4 + 4 * nfix, len);
    for (uint32_t i = 0; i < nfix; i++) {
        uint32_t slot = rd32(blob + 4 + 4 * i), v = vm_u32(SCRIPT_VA + slot);
        vm_w32(SCRIPT_VA + slot, v == 0xFFFFFFFFu ? 0 : SCRIPT_VA + v);
    }
    script_state = SCRIPT_VA;
    vm_w32(script_state + LS_500, 500);
    vm_w32(script_state + LS_LIBFUNCS, 0);   /* the port calls bindings through lua_lib[] */
    lua_valid_lo = SCRIPT_VA;
    lua_valid_hi = SCRIPT_VA + len;
    return 0;
}

uint32_t script_register_handlers(Obj *o)
{
    vaddr L = script_state;
    uint32_t mask = 0;
    if (!o || !o->name) return 0;
    lua_getglobalfast(L, o->name);
    if (lua_type(L, lua_gettop(L)) == LUA_TTABLE) {
        for (int i = 0; i < 25; i++) {
            lua_pushstring(L, event_names[i]);
            lua_gettable(L, -2);
            if (lua_type(L, lua_gettop(L)) == LUA_TFUNCTION) mask |= 1u << i;
            lua_settop(L, -2);
        }
    }
    lua_settop(L, -2);
    return mask;
}

static void push_name(vaddr L, Obj *o) { lua_pushstring(L, o ? o->name : ""); }

static void call_event(Obj *o, int event, Msg *m);
void script_call_event(Obj *o, int event, Msg *m)
{
    int token = second_script_begin(o, m ? m->sender : NULL);   /* (the port's second hero: player/second.h) */
    call_event(o, event, m);
    second_script_end(token);
}

static void call_event(Obj *o, int event, Msg *m)
{
    vaddr L = script_state;
    int n = 0;
    if (script_event_hook) script_event_hook(o, event, m);
    script_current_obj = o;
    lua_gettop(L);
    lua_getglobalfast(L, o->name);
    if (lua_type(L, lua_gettop(L)) != LUA_TTABLE) {
        plat_log(PLAT_LOG_WARN, "Handler called for unknown object: %s", o->name);
        lua_settop(L, -2);
        script_current_obj = NULL;
        return;
    }
    const char *handler;
    if (event == 9) handler = anim_cb_names[m->w1c.i];
    else if (event == 10) handler = brain_cb_names[m->w1c.i];
    else handler = event < 25 ? event_names[event] : "";
    lua_pushstring(L, handler);
    lua_gettable(L, -2);
    lua_getglobalfast(L, o->name);               /* self */
    switch (event) {
    case 0: case 0x12:
        lua_pushnumber(L, (float)m->i0c);
        n = 2;
        break;
    case 1: case 2: case 5: case 6: case 7: case 8: case 0x10: case 0x11: case 0x14:
    case 0x15: case 0x16: case 0x18:
        n = 1;
        break;
    case 3:
        push_name(L, m->sender);
        lua_pushnumber(L, (float)m->w18.i);
        n = 3;
        break;
    case 9: case 10: {
        int kind = m->w1c.i;
        if (kind == 2) {
            push_name(L, m->sender);
            lua_pushnumber(L, (float)m->w18.i);
            n = 3;
        } else if (kind == 0 || kind == 1) {
            push_name(L, m->sender);
            lua_pushnumber(L, (float)m->w18.i);
            lua_pushnumber(L, 0.0f);
            lua_pushnumber(L, (float)m->w20.i);
            if (event == 9) {
                lua_pushnumber(L, m->w24.f);
                if (m->obj30) push_name(L, m->obj30);
                else lua_pushnil(L);
                n = 7;
            } else {
                n = 5;
            }
        }
        break;
    }
    case 0x0b: case 0x0c: case 0x0d: case 0x0e: case 0x0f: case 0x17:
        push_name(L, m->sender);
        n = 2;
        break;
    case 0x13:
        lua_pushnumber(L, m->w14.f);
        lua_pushnumber(L, m->w18.f);
        lua_pushnumber(L, m->w1c.f);
        n = 4;
        break;
    default:
        plat_log(PLAT_LOG_WARN, "Virtual machine was asked to handle unknown script msg: %d",
                 event);
        script_unknown_msgs++;
        lua_settop(L, -2);
        lua_gettop(L);
        script_current_obj = NULL;
        return;
    }
    if (lua_type(L, lua_gettop(L) - n) == LUA_TFUNCTION) {
        if (lua_call(L, n, 0) != 0)
            plat_log(PLAT_LOG_WARN, "Script Error: %s (%s, %s)", lua_err.msg, o->name ? o->name : "?", handler);
    } else {
        lua_settop(L, -1 - (n + 1));
    }
    lua_settop(L, -2);
    lua_gettop(L);
    script_current_obj = NULL;
}

/* ---- ClScriptObj -------------------------------------------------------------------------- */

static int scripts_disabled;          /* PS2 0x4fadd0 bit 1 (dev option) - always off */
static int in_front_end;              /* ClGameConfig::getIsInFrontEnd() */

void script_object_init(Obj *o)
{
    if (scripts_disabled || in_front_end) return;
    if (!script_state) return;   /* (no script VM loaded: the tests) */
    o->handlers = script_register_handlers(o);
    msg_defer_simple(MSG_INIT, o, NULL, 0);           /* OnInit */
}

static void script_handle_message(Obj *o, int type, Msg *m)
{
    if (type >= MSG_SCRIPT_EVENTS || !(o->handlers >> type & 1)) return;
    int pass = (o->flags102 & 0x08) ||
               (m->type != MSG_TRIGGER ||
                ((o->flags101 & 0x10) && (o->flags101 & 0x40) && (o->flags101 & 0x20)));
    if (pass) script_call_event(o, type, m);
}

void script_object_handle_message(Obj *o, int type, Msg *m)
{
    script_handle_message(o, type, m);
}

static const ObjClass script_class = { "ClScriptObj", script_object_init, NULL,
                                        script_handle_message, NULL, NULL, NULL, NULL };
const ObjClass script_class_for_machines = { "ClScriptObj", script_object_init, NULL,
                                             script_handle_message, NULL, NULL, NULL, NULL };

static float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

void script_object_init_fields(Obj *o, const uint8_t *record, uint32_t hash)
{
    /* CEngineObj::CEngineObj flag defaults, then ClScriptObj's */
    o->flags114 = OBJ_IS_ENGINE;
    o->flags101 = 0x70;
    o->flags102 = 0x02;
    memset(o->offset_matrix, 0, sizeof o->offset_matrix);   /* identity (checked: oracle shake) */
    for (int i = 0; i < 4; i++) o->offset_matrix[i][i] = 1.0f;
    o->cls = &script_class;
    o->flags114 |= OBJ_IS_SCRIPT;
    o->flags102 &= 0xF7;
    o->handlers = 0;
    o->name = (const char *)record + 8;
    o->hash = hash;
    o->type = (int)rd32(record);
    o->record = record;
}

Obj *script_object_create(const uint8_t *record, uint32_t hash)
{
    Obj *o = level_alloc(sizeof *o);
    const uint8_t *data = record + 8 + rd32(record + 4);
    script_object_init_fields(o, record, hash);
    o->pos = (Vec3){ rdf(data), rdf(data + 4), rdf(data + 8) };        /* vtable +0x30 */
    o->rot = (Vec3){ rdf(data + 12), rdf(data + 16), rdf(data + 20) }; /* vtable +0x34 */
    o->extra = (Vec3){ rdf(data + 24), rdf(data + 28), rdf(data + 32) };
    return o;
}
