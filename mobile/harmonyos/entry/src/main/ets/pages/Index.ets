import common from '@ohos.app.ability.common';
import display from '@ohos.display';
import jianssh from 'libjianssh_ohos.so';

// Matches jianssh::ui::widgets::Key enum values in include/jianssh/ui/surface.hpp
const KEY_ENTER = 38;
const KEY_TAB = 40;
const KEY_BACKSPACE = 41;
const KEY_ESCAPE = 42;
const KEY_UP = 43;
const KEY_DOWN = 44;
const KEY_LEFT = 45;
const KEY_RIGHT = 46;

@Entry
@Component
struct Index {
  private settings: RenderingContextSettings = new RenderingContextSettings(true);
  private ctx: CanvasRenderingContext2D = new CanvasRenderingContext2D(this.settings);
  private timerId: number = -1;
  private initialized: boolean = false;
  private frameW: number = 0;
  private frameH: number = 0;
  private pixelBuf: ArrayBuffer = new ArrayBuffer(4);
  private lastTapTime: number = 0;
  private lastTouchY: number = 0;
  private density: number = 2.0;

  @State private ctrlSticky: boolean = false;
  @State private altSticky: boolean = false;
  @State private imeText: string = '';
  @State private showKeyboardBar: boolean = true;

  aboutToAppear(): void {
    const ctx = getContext(this) as common.UIAbilityContext;
    try {
      const d = display.getDefaultDisplaySync();
      this.density = d.densityPixels > 0.5 ? d.densityPixels : 2.0;
    } catch (_) {
      this.density = 2.0;
    }
    this.initialized = jianssh.init(ctx.filesDir, ctx.cacheDir, this.density);
    jianssh.setSystemDark(true);
    this.timerId = setInterval(() => {
      this.renderOnce();
    }, 16);
  }

  aboutToDisappear(): void {
    if (this.timerId >= 0) {
      clearInterval(this.timerId);
      this.timerId = -1;
    }
    jianssh.shutdown();
    this.initialized = false;
  }

  private renderOnce(): void {
    if (!this.initialized) return;
    const lw = jianssh.logicalWidth();
    const lh = jianssh.logicalHeight();
    if (lw <= 0 || lh <= 0) return;
    if (lw !== this.frameW || lh !== this.frameH) {
      this.frameW = lw;
      this.frameH = lh;
      this.pixelBuf = new ArrayBuffer(lw * lh * 4);
    }
    if (!jianssh.renderFrame(this.pixelBuf, lw, lh)) return;
    const clamped = new Uint8ClampedArray(this.pixelBuf);
    const imgData = new ImageData(lw, lh, clamped);
    this.ctx.putImageData(imgData, 0, 0);
  }

  private sendKey(key: number): void {
    jianssh.keyInput(key, true, false, this.ctrlSticky, false, this.altSticky, false);
    jianssh.keyInput(key, false, false, false, false, false, false);
    this.ctrlSticky = false;
    this.altSticky = false;
  }

  build() {
    Column() {
      Canvas(this.ctx)
        .width('100%')
        .layoutWeight(1)
        .onAreaChange((_oldArea, newArea) => {
          const wPx = Math.max(1, Math.round(Number(newArea.width) * this.density));
          const hPx = Math.max(1, Math.round(Number(newArea.height) * this.density));
          jianssh.resize(wPx, hPx, this.density);
          this.renderOnce();
        })
        .onTouch((ev: TouchEvent) => {
          if (ev.touches.length === 0) return;
          const t = ev.touches[0];
          const xPx = t.x * this.density;
          const yPx = t.y * this.density;
          if (ev.type === TouchType.Down) {
            const now = Date.now();
            const dbl = (now - this.lastTapTime) < 320;
            this.lastTapTime = now;
            this.lastTouchY = yPx;
            jianssh.pointerButton(0, true, xPx, yPx, dbl);
          } else if (ev.type === TouchType.Move) {
            const dy = yPx - this.lastTouchY;
            this.lastTouchY = yPx;
            jianssh.pointerMove(xPx, yPx);
            if (Math.abs(dy) > 4) {
              jianssh.pointerScroll(dy / 48.0);
            }
          } else if (ev.type === TouchType.Up || ev.type === TouchType.Cancel) {
            jianssh.pointerButton(0, false, xPx, yPx, false);
          }
        })
        .gesture(
          PinchGesture({ fingers: 2 })
            .onActionUpdate((event: GestureEvent) => {
              if (event.scale > 0.5 && event.scale < 2.0) {
                jianssh.adjustScale(event.scale > 1.0 ? 1.02 : 0.98);
              }
            })
        )

      if (this.showKeyboardBar) {
        Row({ space: 6 }) {
          Button('Esc').fontSize(12).height(30).onClick(() => this.sendKey(KEY_ESCAPE))
          Button('Tab').fontSize(12).height(30).onClick(() => this.sendKey(KEY_TAB))
          Button('Ctrl').fontSize(12).height(30)
            .backgroundColor(this.ctrlSticky ? '#1C90FF' : '#242E42')
            .onClick(() => { this.ctrlSticky = !this.ctrlSticky; })
          Button('Alt').fontSize(12).height(30)
            .backgroundColor(this.altSticky ? '#1C90FF' : '#242E42')
            .onClick(() => { this.altSticky = !this.altSticky; })
          Button('↑').fontSize(12).height(30).onClick(() => this.sendKey(KEY_UP))
          Button('↓').fontSize(12).height(30).onClick(() => this.sendKey(KEY_DOWN))
          Button('←').fontSize(12).height(30).onClick(() => this.sendKey(KEY_LEFT))
          Button('→').fontSize(12).height(30).onClick(() => this.sendKey(KEY_RIGHT))
          TextInput({ text: this.imeText, placeholder: '输入' })
            .layoutWeight(1)
            .height(30)
            .fontSize(12)
            .backgroundColor('#0C1018')
            .fontColor('#F6F9FF')
            .onChange((v: string) => {
              if (v.length > 0) {
                jianssh.textInput(v);
                this.imeText = '';
              }
            })
            .onSubmit(() => {
              this.sendKey(KEY_ENTER);
            })
        }
        .width('100%')
        .padding({ left: 6, right: 6, top: 4, bottom: 4 })
        .backgroundColor('#121721')
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor('#0B0E14')
  }
}
