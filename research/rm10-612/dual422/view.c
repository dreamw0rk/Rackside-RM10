// SPDX-License-Identifier: GPL-2.0
// Optional interactive Mac client. Only the main thread touches the SDL window.
// Convert to BGRA before SDL: some backends turn packed 422 into NV12.
#include <CoreVideo/CoreVideo.h>
#include <Accelerate/Accelerate.h>
#include <SDL.h>
#include <Limelight.h>
#include <stdatomic.h>
#include "residual.h"

extern void set_display_sink(void (*cb)(CVPixelBufferRef, const uint8_t *));
static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static vImage_YpCbCrToARGB matrix;
static uint8_t packed[P*2], pixels[P*4];
static atomic_int ready, base_only;
static int enhanced, control, full, rendered, detailed;
static Uint32 last;
static unsigned char keys[256], buttons[6];

static void receive(CVPixelBufferRef src, const uint8_t *uv) {
    // One pending picture. Never wait for the display on the decode thread.
    if (atomic_load(&ready) || !src || CVPixelBufferGetWidth(src)!=W ||
        CVPixelBufferGetHeight(src)!=H || CVPixelBufferGetPixelFormatType(src)!=
        kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        CVPixelBufferGetPlaneCount(src)!=2 ||
        CVPixelBufferLockBaseAddress(src,kCVPixelBufferLock_ReadOnly)) return;
    const uint8_t *y=CVPixelBufferGetBaseAddressOfPlane(src,0);
    const uint8_t *c=CVPixelBufferGetBaseAddressOfPlane(src,1);
    size_t ys=CVPixelBufferGetBytesPerRowOfPlane(src,0);
    size_t cs=CVPixelBufferGetBytesPerRowOfPlane(src,1);
    if (!y || !c || ys<W || cs<W) {
        CVPixelBufferUnlockBaseAddress(src,kCVPixelBufferLock_ReadOnly);
        return;
    }
    enhanced=uv && !atomic_load(&base_only);
    for (int row=0;row<H;row++) {
        const uint8_t *chroma=enhanced ? uv+row*W : c+(row/2)*cs;
        for (int x=0;x<W;x+=16) {
            uint8x16x2_t pair={{vld1q_u8(y+row*ys+x),vld1q_u8(chroma+x)}};
            vst2q_u8(packed+2*(row*W+x),pair);
        }
    }
    CVPixelBufferUnlockBaseAddress(src,kCVPixelBufferLock_ReadOnly);
    const uint8_t bgra[4]={3,2,1,0};
    vImage_Buffer in={packed,H,W,2*W},out={pixels,H,W,4*W};
    if (!vImageConvert_422YpCbYpCr8ToARGB8888(&in,&out,&matrix,bgra,255,kvImageNoFlags))
        atomic_store(&ready,1);
}

// Physical positions. The HDMI computer's selected layout produces the text.
static int vk(SDL_Scancode sc) {
    if (sc>=SDL_SCANCODE_A && sc<=SDL_SCANCODE_Z) return 'A'+sc-SDL_SCANCODE_A;
    if (sc>=SDL_SCANCODE_1 && sc<=SDL_SCANCODE_9) return '1'+sc-SDL_SCANCODE_1;
    if (sc>=SDL_SCANCODE_F1 && sc<=SDL_SCANCODE_F12) return 0x70+sc-SDL_SCANCODE_F1;
    static const uint8_t map[SDL_NUM_SCANCODES]={
        [SDL_SCANCODE_0]='0', [SDL_SCANCODE_SPACE]=32, [SDL_SCANCODE_BACKSPACE]=8,
        [SDL_SCANCODE_TAB]=9, [SDL_SCANCODE_RETURN]=13, [SDL_SCANCODE_ESCAPE]=27,
        [SDL_SCANCODE_PAGEUP]=33, [SDL_SCANCODE_PAGEDOWN]=34, [SDL_SCANCODE_END]=35,
        [SDL_SCANCODE_HOME]=36, [SDL_SCANCODE_LEFT]=37, [SDL_SCANCODE_UP]=38,
        [SDL_SCANCODE_RIGHT]=39, [SDL_SCANCODE_DOWN]=40, [SDL_SCANCODE_DELETE]=46,
        [SDL_SCANCODE_LSHIFT]=160, [SDL_SCANCODE_RSHIFT]=161, [SDL_SCANCODE_LCTRL]=162,
        [SDL_SCANCODE_RCTRL]=163, [SDL_SCANCODE_LALT]=164, [SDL_SCANCODE_RALT]=165,
        [SDL_SCANCODE_SEMICOLON]=186, [SDL_SCANCODE_EQUALS]=187, [SDL_SCANCODE_COMMA]=188,
        [SDL_SCANCODE_MINUS]=189, [SDL_SCANCODE_PERIOD]=190, [SDL_SCANCODE_SLASH]=191,
        [SDL_SCANCODE_GRAVE]=192, [SDL_SCANCODE_LEFTBRACKET]=219, [SDL_SCANCODE_BACKSLASH]=220,
        [SDL_SCANCODE_RIGHTBRACKET]=221, [SDL_SCANCODE_APOSTROPHE]=222, [SDL_SCANCODE_CAPSLOCK]=20
    };
    return (unsigned)sc<SDL_NUM_SCANCODES ? map[sc] : 0;
}
void viewer_release(void) {
    for (int i=1;i<256;i++) if (keys[i]) {
        LiSendKeyboardEvent(i,KEY_ACTION_UP,0);
        keys[i]=0;
    }
    for (int i=1;i<=5;i++) if (buttons[i]) {
        LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,i);
        buttons[i]=0;
    }
    control=0;
}
static void title(Uint32 ticks) {
    char buf[256];
    SDL_snprintf(buf,sizeof(buf),"RM10   |   %.1f fps   |   %s %d/%d   |   F8 %s    F9 Color    F11 Full screen",
                 rendered*1000.0/(ticks-last+1),atomic_load(&base_only)?"4:2:0 only":"4:2:2",
                 detailed,rendered,control?"Input ON":"View only");
    SDL_SetWindowTitle(window,buf);
    last=ticks;
    rendered=detailed=0;
}
void viewer_close(void) {
    set_display_sink(NULL);
    if (texture) SDL_DestroyTexture(texture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    texture=NULL; renderer=NULL; window=NULL;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}
int viewer_open(void) {
    const vImage_YpCbCrPixelRange range={16,128,235,240,255,0,255,0};
    if (vImageConvert_YpCbCrToARGB_GenerateConversion(kvImage_YpCbCrToARGBMatrix_ITU_R_709_2,
        &range,&matrix,kvImage422YpCbYpCr8,kvImageARGB8888,kvImageNoFlags)) return -1;
    SDL_SetMainReady();
    if (SDL_InitSubSystem(SDL_INIT_VIDEO)) return -1;
    window=SDL_CreateWindow("RM10",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                            W/2,H/2,SDL_WINDOW_ALLOW_HIGHDPI|SDL_WINDOW_RESIZABLE
#ifdef RM10_HIDDEN_TEST
                            |SDL_WINDOW_HIDDEN
#endif
                            );
    if (window) renderer=SDL_CreateRenderer(window,-1,0);
    if (renderer) texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_BGRA32,SDL_TEXTUREACCESS_STREAMING,W,H);
    if (!texture || SDL_RenderSetLogicalSize(renderer,W,H)) {
        fprintf(stderr,"SDL: %s\n",SDL_GetError());
        viewer_close();
        return -1;
    }
    full=control=rendered=detailed=0;
    atomic_store(&ready,0);
    atomic_store(&base_only,0);
    title(SDL_GetTicks());
    set_display_sink(receive);
    return 0;
}
int viewer_pump(void) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type==SDL_QUIT) return 0;
        if (e.type==SDL_WINDOWEVENT) {
            if (e.window.event==SDL_WINDOWEVENT_CLOSE) return 0;
            if (e.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                viewer_release();
                title(SDL_GetTicks());
            }
        }
        if (SDL_GetKeyboardFocus()!=window) continue;
        if (e.type==SDL_KEYDOWN || e.type==SDL_KEYUP) {
            SDL_Scancode sc=e.key.keysym.scancode;
            int press=e.type==SDL_KEYDOWN;
            if (e.key.repeat) continue;
            if (press && (e.key.keysym.mod&KMOD_GUI) && (sc==SDL_SCANCODE_Q || sc==SDL_SCANCODE_W))
                return 0;
            if (press && (sc==SDL_SCANCODE_F8 || sc==SDL_SCANCODE_F9 || sc==SDL_SCANCODE_F11)) {
                if (sc==SDL_SCANCODE_F8) { if (control) viewer_release(); else control=1; }
                if (sc==SDL_SCANCODE_F9) atomic_store(&base_only,!atomic_load(&base_only));
                if (sc==SDL_SCANCODE_F11 && !SDL_SetWindowFullscreen(window,full?0:SDL_WINDOW_FULLSCREEN_DESKTOP))
                    full=!full;
                title(SDL_GetTicks());
                continue;
            }
            int k=vk(sc);
            if (!control || !k || (press && (e.key.keysym.mod&KMOD_GUI)) || keys[k]==press) continue;
            keys[k]=press;
            int mods=(e.key.keysym.mod&KMOD_CTRL?MODIFIER_CTRL:0) |
                (e.key.keysym.mod&KMOD_SHIFT?MODIFIER_SHIFT:0) | (e.key.keysym.mod&KMOD_ALT?MODIFIER_ALT:0);
            LiSendKeyboardEvent(k,press?KEY_ACTION_DOWN:KEY_ACTION_UP,mods);
        }
        if (!control) continue;
        if (e.type==SDL_MOUSEMOTION && e.motion.x>=0 && e.motion.x<W && e.motion.y>=0 && e.motion.y<H)
            LiSendMousePositionEvent(e.motion.x,e.motion.y,W,H);
        if (e.type==SDL_MOUSEBUTTONDOWN || e.type==SDL_MOUSEBUTTONUP) {
            int b=e.button.button,press=e.type==SDL_MOUSEBUTTONDOWN;
            if (b<1 || b>5 || buttons[b]==press) continue;
            if (press) {
                if (e.button.x<0 || e.button.x>=W || e.button.y<0 || e.button.y>=H) continue;
                LiSendMousePositionEvent(e.button.x,e.button.y,W,H);
            }
            buttons[b]=press;
            LiSendMouseButtonEvent(press?BUTTON_ACTION_PRESS:BUTTON_ACTION_RELEASE,b);
        }
        if (e.type==SDL_MOUSEWHEEL && e.wheel.y)
            LiSendScrollEvent(SDL_clamp(e.wheel.y,-10,10));
    }
    if (atomic_load(&ready)) {
        int err=SDL_UpdateTexture(texture,NULL,pixels,W*4);
        detailed+=enhanced;
        atomic_store(&ready,0);
        if (err || SDL_RenderClear(renderer) || SDL_RenderCopy(renderer,texture,NULL,NULL)) return -1;
        SDL_RenderPresent(renderer);
        rendered++;
    }
    if (SDL_GetTicks()-last>=1000) title(SDL_GetTicks());
    return 1;
}
