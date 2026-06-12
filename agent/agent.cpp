// vanityagent.dll -- JVMTI/JNI agent for Minecraft Java 1.8.9. Injected into javaw, it reads the
// hotbar/cursor item every ~16 ms and publishes flags (weapon, block, screen, splittable) to shared
// memory for VanityClicker's gates. Read-only: it never touches input. Field/method names are
// tried as MCP (dev) then SRG (prod); anything unresolved simply reports 0.
#include <windows.h>
#include <jni.h>
#include <jvmti.h>
#include <cstring>
#include "held.h"

static jvmtiEnv* g_jvmti = nullptr;
static HMODULE   g_self  = nullptr;   // this DLL, for self-unload via FreeLibraryAndExitThread
static JavaVM*   g_vm    = nullptr;   // attached VM, detached before unloading
static HANDLE    g_owner = nullptr;   // handle to the VanityClicker process; signaled when it exits

// Has VanityClicker gone away (closed or force-killed)? Lazily opens the owner section it published,
// then a SYNCHRONIZE handle to that process; the handle goes signaled the moment the process dies,
// however it died. Fails safe (reports "alive") until it can establish the handle.
static bool ownerGone() {
    if (!g_owner) {
        HANDLE m = OpenFileMappingW(FILE_MAP_READ, FALSE, OWNER_MAP_NAME);
        if (!m) return false;
        DWORD pid = 0;
        if (DWORD* p = (DWORD*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof(DWORD))) {
            pid = *p; UnmapViewOfFile(p);
        }
        CloseHandle(m);
        if (!pid) return false;
        g_owner = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (!g_owner) return false;
    }
    return WaitForSingleObject(g_owner, 0) == WAIT_OBJECT_0;
}

static HeldState* mapState() {
    HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                  0, sizeof(HeldState), HELD_MAP_NAME);
    if (!m) return nullptr;
    return (HeldState*)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(HeldState));
}

// Find a loaded class by JNI signature, returned as a global ref. Called until each class
// resolves, then cached.
static jclass findClass(JNIEnv* env, const char* sig) {
    jint n = 0; jclass* cs = nullptr;
    if (g_jvmti->GetLoadedClasses(&n, &cs) != JVMTI_ERROR_NONE) return nullptr;
    jclass result = nullptr;
    for (jint i = 0; i < n && !result; i++) {
        char* s = nullptr;
        if (g_jvmti->GetClassSignature(cs[i], &s, nullptr) == JVMTI_ERROR_NONE && s) {
            if (strcmp(s, sig) == 0) result = (jclass)env->NewGlobalRef(cs[i]);
            g_jvmti->Deallocate((unsigned char*)s);
        }
    }
    g_jvmti->Deallocate((unsigned char*)cs);
    return result;
}
static jfieldID field(JNIEnv* env, jclass k, const char* mcp, const char* srg, const char* sig) {
    jfieldID f = env->GetFieldID(k, mcp, sig);
    if (!f) { env->ExceptionClear(); f = env->GetFieldID(k, srg, sig); }
    if (!f) env->ExceptionClear();
    return f;
}
static jfieldID staticField(JNIEnv* env, jclass k, const char* mcp, const char* srg, const char* sig) {
    jfieldID f = env->GetStaticFieldID(k, mcp, sig);
    if (!f) { env->ExceptionClear(); f = env->GetStaticFieldID(k, srg, sig); }
    if (!f) env->ExceptionClear();
    return f;
}
static jmethodID method(JNIEnv* env, jclass k, const char* mcp, const char* srg, const char* sig) {
    jmethodID m = env->GetMethodID(k, mcp, sig);
    if (!m) { env->ExceptionClear(); m = env->GetMethodID(k, srg, sig); }
    if (!m) env->ExceptionClear();
    return m;
}

static void agentLog(const wchar_t* msg) {
    OutputDebugStringW(L"[vanityagent] "); OutputDebugStringW(msg); OutputDebugStringW(L"\n");
}

static DWORD WINAPI agentMain(LPVOID) {
    agentLog(L"thread start");

    HeldState* state = nullptr;
    while (!(state = mapState())) Sleep(200);   // shared memory maps immediately, but be patient

    // Wait for the JVM and attach, retrying forever. Injection can beat Minecraft's startup; the old
    // code gave up on the first miss, which left the agent permanently dead for that process.
    JNIEnv* env = nullptr;
    for (;;) {
        if (ownerGone()) { agentLog(L"owner gone before attach -> unloading"); FreeLibraryAndExitThread(g_self, 0); }
        HMODULE jvm = GetModuleHandleW(L"jvm.dll");
        if (jvm) {
            typedef jint (JNICALL *GetVMs)(JavaVM**, jsize, jsize*);
            auto getVMs = reinterpret_cast<GetVMs>(
                              reinterpret_cast<void*>(GetProcAddress(jvm, "JNI_GetCreatedJavaVMs")));
            JavaVM* vms[1]; jsize cnt = 0;
            if (getVMs && getVMs(vms, 1, &cnt) == JNI_OK && cnt >= 1 &&
                vms[0]->AttachCurrentThread((void**)&env, nullptr) == JNI_OK &&
                vms[0]->GetEnv((void**)&g_jvmti, JVMTI_VERSION_1_0) == JNI_OK) {
                g_vm = vms[0];
                break;
            }
        }
        Sleep(200);
    }
    agentLog(L"attached to JVM");
    bool loggedMc = false;

    // Resolved lazily: Minecraft classes load over time and the player exists only in-world.
    jclass    mcClass = nullptr, invClass = nullptr, stackClass = nullptr;
    jclass    clsSword = nullptr, clsAxe = nullptr, clsBlock = nullptr;
    jfieldID  fThe = nullptr, fThePlayer = nullptr, fInventory = nullptr, fScreen = nullptr;
    jmethodID midCurrent = nullptr, midGetItem = nullptr, midItemStack = nullptr, midStackable = nullptr;
    jobject   mc = nullptr;

    for (;;) {
        if (!mcClass) {
            mcClass = findClass(env, "Lnet/minecraft/client/Minecraft;");
            if (mcClass) {
                fThe       = staticField(env, mcClass, "theMinecraft", "field_71432_P",
                                         "Lnet/minecraft/client/Minecraft;");
                fThePlayer = field(env, mcClass, "thePlayer", "field_71439_g",
                                   "Lnet/minecraft/client/entity/EntityPlayerSP;");
                fScreen    = field(env, mcClass, "currentScreen", "field_71462_r",
                                   "Lnet/minecraft/client/gui/GuiScreen;");
            }
        }
        if (mcClass && fThe && !mc) {
            jobject m = env->GetStaticObjectField(mcClass, fThe);
            if (m) {
                mc = env->NewGlobalRef(m); env->DeleteLocalRef(m);
                if (!loggedMc) { agentLog(L"Minecraft singleton resolved"); loggedMc = true; }
            }
        }
        if (!clsSword)  clsSword  = findClass(env, "Lnet/minecraft/item/ItemSword;");
        if (!clsAxe)    clsAxe    = findClass(env, "Lnet/minecraft/item/ItemAxe;");
        if (!clsBlock)  clsBlock  = findClass(env, "Lnet/minecraft/item/ItemBlock;");
        if (!invClass)  invClass  = findClass(env, "Lnet/minecraft/entity/player/InventoryPlayer;");
        if (invClass && !midCurrent)
            midCurrent = method(env, invClass, "getCurrentItem", "func_70448_g",
                                "()Lnet/minecraft/item/ItemStack;");
        if (invClass && !midItemStack)   // the stack held on the cursor while a GUI is open
            midItemStack = method(env, invClass, "getItemStack", "func_70445_o",
                                  "()Lnet/minecraft/item/ItemStack;");
        if (!stackClass) stackClass = findClass(env, "Lnet/minecraft/item/ItemStack;");
        if (stackClass && !midGetItem)
            midGetItem = method(env, stackClass, "getItem", "func_77973_b",
                                "()Lnet/minecraft/item/Item;");
        if (stackClass && !midStackable)   // ItemStack.isStackable(): maxStackSize > 1 and not a damaged tool
            midStackable = method(env, stackClass, "isStackable", "func_77985_e", "()Z");

        // inventory is declared on EntityPlayer; resolve it from the live player's class.
        if (mc && fThePlayer && !fInventory) {
            jobject player = env->GetObjectField(mc, fThePlayer);
            if (player) {
                jclass pcls = env->GetObjectClass(player);
                fInventory = field(env, pcls, "inventory", "field_71071_by",
                                   "Lnet/minecraft/entity/player/InventoryPlayer;");
                env->DeleteLocalRef(pcls);
                env->DeleteLocalRef(player);
            }
        }

        long screen = 0;
        if (mc && fScreen) {
            jobject scr = env->GetObjectField(mc, fScreen);
            if (scr) { screen = 1; env->DeleteLocalRef(scr); }
        }

        long weapon = 0, block = 0, splittable = 0;
        if (mc && fThePlayer && fInventory && midCurrent && midGetItem) {
            jobject player = env->GetObjectField(mc, fThePlayer);
            if (player) {
                jobject inv = env->GetObjectField(player, fInventory);
                if (inv) {
                    jobject stack = env->CallObjectMethod(inv, midCurrent);
                    if (stack) {
                        jobject item = env->CallObjectMethod(stack, midGetItem);
                        if (item) {
                            if ((clsSword && env->IsInstanceOf(item, clsSword)) ||
                                (clsAxe   && env->IsInstanceOf(item, clsAxe)))   weapon = 1;
                            if (clsBlock && env->IsInstanceOf(item, clsBlock))   block  = 1;
                            env->DeleteLocalRef(item);
                        }
                        env->DeleteLocalRef(stack);
                    }
                    // Cursor item: a stackable stack being carried means a drag is a stack split.
                    // ItemStack.isStackable() is false for potions, armor, tools, weapons (max stack 1).
                    if (midItemStack && midStackable) {
                        jobject cursor = env->CallObjectMethod(inv, midItemStack);
                        if (cursor) {
                            if (env->CallBooleanMethod(cursor, midStackable)) splittable = 1;
                            env->DeleteLocalRef(cursor);
                        }
                    }
                    env->DeleteLocalRef(inv);
                }
                env->DeleteLocalRef(player);
            }
        }
        if (env->ExceptionCheck()) env->ExceptionClear();

        // Only the Minecraft process advances the heartbeat. A non-MC javaw (IDE, Gradle daemon)
        // never resolves the Minecraft singleton, so it never marks the agent "live" -- which keeps
        // injecting into every javaw harmless.
        if (mc) {
            state->weapon     = weapon;
            state->block      = block;
            state->screen     = screen;
            state->splittable = splittable;
            state->heartbeat++;
        }

        // VanityClicker closed or was killed: clean up and unload this DLL from javaw.
        if (ownerGone()) {
            agentLog(L"owner gone -> unloading agent");
            if (mc)         env->DeleteGlobalRef(mc);
            if (mcClass)    env->DeleteGlobalRef(mcClass);
            if (invClass)   env->DeleteGlobalRef(invClass);
            if (stackClass) env->DeleteGlobalRef(stackClass);
            if (clsSword)   env->DeleteGlobalRef(clsSword);
            if (clsAxe)     env->DeleteGlobalRef(clsAxe);
            if (clsBlock)   env->DeleteGlobalRef(clsBlock);
            if (g_vm)    g_vm->DetachCurrentThread();
            if (state)   UnmapViewOfFile(state);
            if (g_owner) CloseHandle(g_owner);
            FreeLibraryAndExitThread(g_self, 0);   // unmaps the DLL and exits this thread; never returns
        }
        Sleep(16);   // ~60 Hz: the cursor/screen flags engage within a frame, inside the click gap
    }
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = self;
        DisableThreadLibraryCalls(self);
        CreateThread(nullptr, 0, agentMain, nullptr, 0, nullptr);
    }
    return TRUE;
}
