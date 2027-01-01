/*
  Adventure watch for ESP32-S3 N16R8
  On the clock: turn or press = menu
  In the menu:  turn = move, press = open
  Everywhere:   hold 1 second = go back
*/
#include <Wire.h>
#include <Preferences.h>
#include <U8g2lib.h>
#include <RTClib.h>
#include <TinyGPSPlus.h>
#include <BLEDevice.h>
#include <BLEServer.h>


// change 1 to -1 if tilting moves the wrong way
const int TILT_X = 1, TILT_Y = 1;

const int GPS_RX = 17, GPS_TX = 18, ENC_CLK = 4, ENC_DT = 5, ENC_SW = 6;
const int BUZZER = 7, RGB_PIN = 48, MPU = 0x69;

U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
RTC_DS3231 rtc;
TinyGPSPlus gps;
Preferences prefs;

const char *ITEMS[] = {"Snake", "Pong", "Car Dodge", "Reaction", "Alarm",
  "Stopwatch", "Timer", "Set Time", "Steps", "GPS Speed", "Trip", "Find Home",
  "World Clock", "Level", "Counter", "Dice", "Coin Toss", "Torch", "Disco",
  "SOS Light", "Screen Flip", "3D Cube", "Music", "Space Flight", "High Scores", "GPS Info", "Compass", "Flappy 3D", "Controls"};
enum { SNAKE, PONG, DODGE, REACT, ALARM, STOPW, TIMER, SETTIME, STEPS, SPEED,
  TRIP, HOME, WORLD, LEVEL, COUNTER, DICE, COIN, TORCH, DISCO, SOS, FLIP, CUBE, MUSIC, SPACE, SCORES, GPSINFO, COMPASS, FLAPPY, CTRL, COUNT };
const int SHOW[] = {SPACE, DODGE, FLAPPY, SNAKE, SCORES, MUSIC, GPSINFO,
                    COMPASS, CUBE, ALARM, STOPW, TIMER};
const int SHOWN = sizeof(SHOW) / sizeof(SHOW[0]);
const int CLOCK = -2, MENU = -1;

int app = CLOCK, sel = 0, step_ = 0, valH, valM, alarmH, alarmM, lastDay = -1;
bool rtcOk, alarmOn, ringing = false, manual = false, over = false;
int light = 0, steps = 0, counter = 0, city = 0, dice = 1, orient, timerMin = 1;
bool heads = true, swRun = false, tmRun = false;
unsigned long swStart, swSaved = 0, tmEnd, tick, goTime, reaction = 0;
uint32_t baseUnix; unsigned long baseMs;
double trip = 0, lastLat = 0, lastLng = 0, homeLat, homeLng;
float tiltX = 0, tiltY = 0, tiltZ = 1;
float zeroRoll = 0, zeroPitch = 0, slide = 0;
unsigned long openedAt = 0, overAt = 0;
volatile int turns = 0;

float baseTX, baseTY;
int best[COUNT] = {0};
String message;
unsigned long messageAt = 0, findUntil = 0;
int ledR = 0, ledG = 0, ledB = 0;
bool netOk = false;
float shipX = 0, shipY = 0, rockX, rockY, rockZ;
int last_ = 0, zoom = 2, song = 0, note = -1, trailN = 0;
double trailLat[60], trailLng[60];
const int ZOOM[] = {50, 100, 250, 500, 1000, 5000};   // map radius, metres
struct Note { int f, d; };             // pitch, length (0 length = end)
const char *SONGS[] = {"Birthday", "Jingle Bells", "Fur Elise",
                       "Ode to Joy", "Twinkle", "Mary's Lamb"};
const Note TUNE[6][32] = {
 {{392,1},{392,1},{440,2},{392,2},{523,2},{494,4},{392,1},{392,1},{440,2},{392,2},{587,2},{523,4},
  {392,1},{392,1},{784,2},{659,2},{523,2},{494,2},{440,4},{698,1},{698,1},{659,2},{523,2},{587,2},{523,4}},
 {{330,2},{330,2},{330,4},{330,2},{330,2},{330,4},{330,2},{392,2},{262,3},{294,1},{330,6},
  {349,2},{349,2},{349,3},{349,1},{349,2},{330,2},{330,2},{330,2},{294,2},{294,2},{330,2},{294,4},{392,4}},
 {{659,1},{622,1},{659,1},{622,1},{659,1},{494,1},{587,1},{523,1},{440,3},{262,1},{330,1},{440,1},
  {494,3},{330,1},{415,1},{494,1},{523,3}},
 {{330,2},{330,2},{349,2},{392,2},{392,2},{349,2},{330,2},{294,2},{262,2},{262,2},{294,2},{330,2},{330,3},{294,1},{294,4}},
 {{262,2},{262,2},{392,2},{392,2},{440,2},{440,2},{392,4},{349,2},{349,2},{330,2},{330,2},{294,2},{294,2},{262,4}},
 {{330,2},{294,2},{262,2},{294,2},{330,2},{330,2},{330,4},{294,2},{294,2},{294,4},{330,2},{392,2},{392,4},
  {330,2},{294,2},{262,2},{294,2},{330,2},{330,2},{330,2},{330,2},{294,2},{294,2},{330,2},{294,2},{262,4}}};

bool timeOk = false, useTilt = false;
float birdY = 30, birdV = 0;
int pipeX = 128, gapY = 30;
// games
int sx[100], sy[100], len, dir, fx, fy, score;
float bx, by, vx, vy;
int pad, lane, carY, carLane;

void IRAM_ATTR onTurn() {
  static uint8_t state = 3;
  static int8_t acc = 0;
  static const int8_t table[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};
  state = ((state << 2) | (digitalRead(ENC_CLK) << 1) | digitalRead(ENC_DT)) & 15;
  acc += table[state];
  if ((state & 3) == 3) {          // knob has clicked into place
    if (acc >= 3) turns++;
    if (acc <= -3) turns--;
    acc = 0;
  }
}

int wrap(int v, int n) { return ((v % n) + n) % n; }
DateTime nowT() { return DateTime(baseUnix + (millis() - baseMs) / 1000); }
void setClock(DateTime t) {
  baseUnix = t.unixtime();
  baseMs = millis();
  timeOk = true;
  if (rtcOk) rtc.adjust(t);
}
void applyScreen() {
  const u8g2_cb_t *r[] = {U8G2_R0, U8G2_R2, U8G2_MIRROR};
  oled.setDisplayRotation(r[orient]);
}

void newFood() { fx = random(0, 31); fy = random(0, 13); }

bool isGame(int a) { return (a >= 0 && a <= DODGE) || a == SPACE || a == FLAPPY; }
void newRock() {                       // aimed near the ship
  rockX = constrain(shipX + random(-20, 21), -45, 45);
  rockY = constrain(shipY + random(-8, 9), -16, 16);
  rockZ = 0;
}
void saveBest() {
  if (score <= best[app]) return;
  best[app] = score;
  prefs.putInt(("hi" + String(app)).c_str(), score);
}

void wheel(int pos, int level) {       // RGB gradient
  pos &= 255;
  int a = pos % 85 * level / 85, b = level - a;
  if (pos < 85) rgbLedWrite(RGB_PIN, b, a, 0);
  else if (pos < 170) rgbLedWrite(RGB_PIN, 0, b, a);
  else rgbLedWrite(RGB_PIN, a, 0, b);
}

void stars(int t) {                    // flying through space
  for (int i = 0; i < 24; i++) {
    int z = 63 - (t + i * 11) % 64;
    int x = 64 + ((i * 37) % 101 - 50) * 16 / (z + 6);
    int y = 32 + ((i * 53) % 61 - 30) * 16 / (z + 6);
    if (x >= 0 && x < 127 && y >= 0 && y < 63)
      oled.drawBox(x, y, z < 16 ? 2 : 1, z < 16 ? 2 : 1);
  }
}

void startup() {
  oled.setFont(u8g2_font_6x12_tr);
  for (int i = 0; i < 100; i++) {
    oled.clearBuffer();
    stars(i * 2);
    cube(64, 30, 2 + min(i, 40) / 2.5, i / 9.0, i / 13.0);
    if (i > 45) {
      oled.setFont(u8g2_font_logisoso18_tr);
      center("NOVA", 63);
    }
    oled.sendBuffer();
    wheel(i * 5, 150);
    if (i % 12 == 0) tone(BUZZER, 400 + i * 12, 90);
    delay(15);
  }
  rgbLedWrite(RGB_PIN, 0, 0, 0);
}

void startGame() {
  over = false;
  score = 0;
  baseTX = tiltX; baseTY = tiltY;
  if (app == SNAKE) {
    len = 4; dir = 0;
    for (int i = 0; i < len; i++) { sx[i] = 10 - i; sy[i] = 6; }
    newFood();
  }
  if (app == PONG) { bx = 64; by = 20; vx = 3; vy = 2; pad = 50; }
  if (app == DODGE) { lane = 1; carLane = random(3); carY = 10; }
  if (app == SPACE) { shipX = shipY = 0; newRock(); }
  if (app == FLAPPY) { birdY = 30; birdV = 0; pipeX = 128; gapY = 34; }
}

void openApp(int a) {
  app = a;
  step_ = 0;
  openedAt = millis();
  zeroRoll = atan2(tiltX, tiltZ);
  zeroPitch = atan2(tiltY, tiltZ);
  if (isGame(a)) startGame();
  if (a == ALARM) { valH = alarmH; valM = alarmM; }
  if (a == SETTIME) { valH = nowT().hour(); valM = nowT().minute(); }
}

void press() {
  if (app == CLOCK) app = MENU;
  else if (app == MENU) openApp(SHOW[sel]);
  else if (app == MUSIC) note = note < 0 ? 0 : -1;
  else if (app == CUBE) openApp(CUBE);       // press = re-centre
  else if (app == FLAPPY && !over) birdV = -3.2;
  else if (isGame(app)) { if (over) startGame(); }
  else if (app == REACT) {
    if (step_ == 0) { step_ = 1; goTime = millis() + 1000 + random(3000); }
    else { reaction = step_ == 2 ? millis() - goTime : 0; step_ = 0; }
  }
  else if (app == ALARM) {
    if (++step_ == 3) {
      alarmH = valH; alarmM = valM;
      prefs.putInt("h", alarmH);
      prefs.putInt("m", alarmM);
      prefs.putBool("on", alarmOn);
      app = MENU;
    }
  }
  else if (app == SETTIME) {
    if (++step_ == 2) {
      DateTime n = nowT();
      setClock(DateTime(n.year(), n.month(), n.day(), valH, valM, 0));
      manual = true;
      app = CLOCK;
    }
  }
  else if (app == STOPW) {
    if (swRun) swSaved += millis() - swStart;
    else swStart = millis();
    swRun = !swRun;
  }
  else if (app == TIMER) { tmRun = !tmRun; tmEnd = millis() + timerMin * 60000UL; }
  else if (app == HOME && gps.location.isValid()) {
    homeLat = gps.location.lat(); homeLng = gps.location.lng();
    prefs.putDouble("lat", homeLat);
    prefs.putDouble("lng", homeLng);
  }
  else if (app == COUNTER) counter++;
  else if (app == DICE) dice = random(1, 7);
  else if (app == COIN) heads = random(2);
  else if (app == TORCH || app == DISCO || app == SOS) {
    int m = app == TORCH ? 1 : app == DISCO ? 2 : 3;
    light = light == m ? 0 : m;
  }
}

void turned(int t) {
  if (app == CLOCK) app = MENU;
  else if (app == MENU) { sel = wrap(sel + t, SHOWN); slide = t > 0 ? 16 : -16; }
  else if (app == HOME) zoom = constrain(zoom + t, 0, 5);
  else if (app == MUSIC) { song = wrap(song + t, 6); note = -1; }
  else if (app == GPSINFO) step_ = wrap(step_ + t, 3);
  else if (app == CTRL) { useTilt = !useTilt; prefs.putBool("tilt", useTilt); }
  else if (app == SPACE) shipX = constrain(shipX + t * 8, -45, 45);
  else if (app == SNAKE) dir = wrap(dir + (t > 0 ? 1 : -1), 4);
  else if (app == PONG) pad = constrain(pad + t * 14, 0, 100);
  else if (app == DODGE) lane = constrain(lane + (t > 0 ? 1 : -1), 0, 2);
  else if (app == ALARM || app == SETTIME) {
    if (step_ == 0) valH = wrap(valH + t, 24);
    else if (step_ == 1) valM = wrap(valM + t, 60);
    else alarmOn = !alarmOn;
  }
  else if (app == STOPW) { swRun = false; swSaved = 0; }
  else if (app == TIMER && !tmRun) timerMin = constrain(timerMin + t, 1, 99);
  else if (app == STEPS) steps = 0;
  else if (app == TRIP) trip = 0;
  else if (app == WORLD) city = wrap(city + t, 3);
  else if (app == COUNTER) counter += t;
  else if (app == FLIP) {
    orient = wrap(orient + t, 3);
    prefs.putInt("rot", orient);
    applyScreen();
  }
}

void readControls() {
  noInterrupts();
  int t = turns;
  turns = 0;
  interrupts();
  if (t) turned(t);

  static bool was = HIGH, held = false;
  static unsigned long changed = 0;
  bool b = digitalRead(ENC_SW);
  if (b != was && millis() - changed > 30) {
    changed = millis();
    was = b;
    if (b == LOW) {
      held = false;
      tone(BUZZER, 2500, 30);
      if (ringing) { ringing = false; held = true; }
      else if (app == REACT || (app == FLAPPY && !over)) { press(); held = true; }
    } else if (!held) press();
  }
  if (was == LOW && !held && millis() - changed > 1000) {
    held = true;
    note = -1;
    app = (app == MENU) ? CLOCK : MENU;
  }
}

void updateGame() {
  static unsigned long last = 0;
  unsigned long wait = app == SNAKE ? 220 : 50;
  if (over || millis() - openedAt < 400 || millis() - last < wait) return;
  last = millis();
  float tx = (tiltX - baseTX) * TILT_X, ty = (tiltY - baseTY) * TILT_Y;
  if (!useTilt) tx = ty = 0;
  if (useTilt && app == PONG) pad = constrain((int)(50 + tx * 140), 0, 100);
  if (useTilt && app == DODGE) {       // gap stops flickering between lanes
    if (tx < -0.25) lane = 0;
    else if (tx > 0.25) lane = 2;
    else if (fabs(tx) < 0.15) lane = 1;
  }
  if (app == SPACE && fabs(tx) + fabs(ty) > 0.08) {
    shipX = constrain(tx * 110, -45, 45);
    shipY = constrain(ty * 45, -16, 16);
  }
  if (app == SNAKE && max(fabs(tx), fabs(ty)) > 0.2) {
    int want = fabs(tx) > fabs(ty) ? (tx > 0 ? 0 : 2) : (ty > 0 ? 1 : 3);
    if ((want + 2) % 4 != dir) dir = want;     // no reversing
  }
  if (app == SNAKE) {
    int x = sx[0] + (dir == 0) - (dir == 2);
    int y = sy[0] + (dir == 1) - (dir == 3);
    x = wrap(x, 32); y = wrap(y, 13);
    for (int i = 0; i < len - 1; i++) if (sx[i] == x && sy[i] == y) over = true;
    for (int i = len - 1; i > 0; i--) { sx[i] = sx[i-1]; sy[i] = sy[i-1]; }
    sx[0] = x; sy[0] = y;
    if (x == fx && y == fy) {
      if (len < 99) { sx[len] = sx[len-1]; sy[len] = sy[len-1]; len++; }
      score++; tone(BUZZER, 3000, 40);
      bool onBody = true;
      while (onBody) {
        newFood();
        onBody = false;
        for (int i = 0; i < len; i++) if (sx[i] == fx && sy[i] == fy) onBody = true;
      }
    }
  } else if (app == PONG) {
    bx += vx; by += vy;
    if (bx <= 0 || bx >= 126) vx = -vx;
    if (by <= 12) vy = fabs(vy);
    if (by >= 58 && vy > 0) {
      if (bx >= pad - 2 && bx <= pad + 28) { vy = -vy; score++; tone(BUZZER, 3000, 30); }
      else over = true;
    }
  } else if (app == SPACE) {
    rockZ += 0.025 + min(score, 30) * 0.001;
    if (rockZ >= 1) {
      if (fabs(rockX - shipX) < 13 && fabs(rockY - shipY) < 10) over = true;
      else { score++; newRock(); }
    }
  } else if (app == FLAPPY) {
    birdV += 0.45;
    birdY += birdV;
    pipeX -= 3;
    if (pipeX < -12) { pipeX = 128; gapY = random(28, 46); score++; }
    if (birdY < 14 || birdY > 61) over = true;
    if (pipeX < 34 && pipeX > 14 && fabs(birdY - gapY) > 13) over = true;
  } else {
    carY += 2 + score / 8;
    if (carY > 44 && carY < 64 && carLane == lane) over = true;
    if (carY >= 64) { carY = 10; carLane = random(3); score++; }
  }
  if (over) { overAt = millis(); saveBest(); tone(BUZZER, 200, 400); }
}

void center(const char *s, int y) {
  oled.drawStr((128 - oled.getStrWidth(s)) / 2, y, s);
}

// spinning wireframe cube
void cube(int cx, int cy, float size, float a, float b) {
  int px[8], py[8];
  for (int i = 0; i < 8; i++) {
    float x = i & 1 ? 1 : -1, y = i & 2 ? 1 : -1, z = i & 4 ? 1 : -1;
    float x2 = x * cos(a) - z * sin(a), z2 = x * sin(a) + z * cos(a);
    float y2 = y * cos(b) - z2 * sin(b), z3 = y * sin(b) + z2 * cos(b);
    float k = size * 3 / (z3 + 4);
    px[i] = cx + x2 * k;
    py[i] = cy + y2 * k;
  }
  for (int i = 0; i < 8; i++)
    for (int bit = 1; bit < 8; bit <<= 1)
      if (!(i & bit)) oled.drawLine(px[i], py[i], px[i | bit], py[i | bit]);
}

void box3d(int x, int y, int w, int h) {
  int d = w / 4 + 1;
  oled.drawFrame(x, y, w, h);
  oled.drawFrame(x + d, y - d, w, h);
  oled.drawLine(x, y, x + d, y - d);
  oled.drawLine(x + w - 1, y, x + w - 1 + d, y - d);
  oled.drawLine(x + w - 1, y + h - 1, x + w - 1 + d, y + h - 1 - d);
}

void house(int x, int y) {
  oled.drawTriangle(x - 5, y - 1, x + 5, y - 1, x, y - 6);
  oled.drawBox(x - 3, y - 1, 7, 6);
}

// north is up, you are in the middle
void drawMap() {
  char t[24];
  snprintf(t, sizeof(t), "%dm", ZOOM[zoom]);
  oled.drawStr(0, 9, t);
  oled.drawStr(0, 63, "N^");
  oled.drawCircle(64, 32, 31);
  oled.drawCircle(64, 32, 16);
  oled.drawDisc(64, 32, 2);
  if (!gps.location.isValid()) { oled.drawStr(0, 36, "No GPS"); return; }
  double la = gps.location.lat(), ln = gps.location.lng();
  float scale = 31.0 / ZOOM[zoom];
  for (int i = 0; i < trailN; i++) {
    double d = TinyGPSPlus::distanceBetween(la, ln, trailLat[i], trailLng[i]) * scale;
    double c = radians(TinyGPSPlus::courseTo(la, ln, trailLat[i], trailLng[i]));
    if (d < 31) oled.drawPixel(64 + d * sin(c), 32 - d * cos(c));
  }
  if (homeLat == 0) { oled.drawStr(98, 63, "Press"); return; }
  double m = TinyGPSPlus::distanceBetween(la, ln, homeLat, homeLng);
  double c = radians(TinyGPSPlus::courseTo(la, ln, homeLat, homeLng));
  double d = min(m * scale, 27.0);
  house(64 + d * sin(c), 32 - d * cos(c));
  snprintf(t, sizeof(t), "%.0fm", m);
  oled.drawStr(98, 63, t);
}

// car seen from behind: body, roof, rear window, lights, wheels
void car(int x, int y, int w) {
  int h = max(3, w / 3), t = max(2, w / 4);
  oled.drawFrame(x - w / 2, y - h, w, h);
  oled.drawLine(x - w / 2 + 1, y - h, x - w / 4, y - h - t);
  oled.drawLine(x + w / 2 - 2, y - h, x + w / 4, y - h - t);
  oled.drawHLine(x - w / 4, y - h - t, w / 2);
  oled.drawBox(x - w / 2, y, max(2, w / 5), max(2, h / 2));
  oled.drawBox(x + w / 2 - max(2, w / 5), y, max(2, w / 5), max(2, h / 2));
  oled.drawBox(x - w / 2 + 2, y - h + 2, 2, 2);
  oled.drawBox(x + w / 2 - 4, y - h + 2, 2, 2);
}

void draw() {
  char top[24] = "", big[16] = "", small[28] = "";
  oled.clearBuffer();
  oled.setFont(u8g2_font_6x12_tr);

  if (message.length() && millis() - messageAt < 8000) {
    center("MESSAGE", 10);
    for (unsigned i = 0; i < message.length() && i < 60; i += 20)
      oled.drawStr(4, 28 + i / 20 * 13, message.substring(i, i + 20).c_str());
    oled.sendBuffer();
    return;
  }

  if (app == MENU) {
    cube(10, 8, 5, millis() / 600.0, 0.5);
    cube(118, 8, 5, -millis() / 600.0, 0.5);
    center("MENU", 11);
    slide *= 0.6;
    int o = slide;
    if (abs(o) < 8) center(ITEMS[SHOW[wrap(sel - 1, SHOWN)]], 25 + o);
    oled.drawFrame(8, 30, 108, 17);             // front of the bar
    oled.drawLine(8, 30, 12, 27);
    oled.drawLine(12, 27, 119, 27);             // top
    oled.drawLine(115, 30, 119, 27);
    oled.drawLine(119, 27, 119, 43);            // side
    oled.drawLine(115, 46, 119, 43);
    center(ITEMS[SHOW[sel]], 43 + o / 2);
    if (abs(o) < 8) center(ITEMS[SHOW[wrap(sel + 1, SHOWN)]], 61 + o);
    int bob = 2 * sin(millis() / 150.0);
    oled.drawTriangle(1 + bob, 34, 1 + bob, 42, 5 + bob, 38);
    oled.sendBuffer();
    return;
  }

  unsigned long age = millis() - openedAt;
  if (app >= 0 && age < 400) {
    cube(64, 32, 3 + age / 12.0, age / 110.0, age / 160.0);
    oled.drawFrame(64 - age / 6, 32 - age / 12, age / 3, age / 6);
    oled.sendBuffer();
    return;
  }

  if (isGame(app)) {
    snprintf(top, sizeof(top), "%s %d  HI %d", ITEMS[app], score, best[app]);
    oled.drawStr(0, 9, top);
    if (app == SNAKE) {
      for (int i = 0; i < len; i++) {   // raised blocks with shadows
        int x = sx[i] * 4, y = 12 + sy[i] * 4;
        oled.drawBox(x, y, 3, 3);
        oled.drawHLine(x + 1, y + 4, 3);
        oled.drawVLine(x + 4, y + 1, 3);
      }
      oled.drawFrame(fx * 4, 12 + fy * 4, 4, 4);
    } else if (app == PONG) {
      oled.drawLine(24, 12, 0, 63);     // table seen at an angle
      oled.drawLine(104, 12, 127, 63);
      oled.drawHLine(24, 12, 81);
      int rad = 1 + max(0, (int)by - 12) / 12;
      oled.drawDisc(constrain((int)bx, rad, 127 - rad), (int)by, rad);
      box3d(pad, 59, 28, 4);
    } else if (app == SPACE) {
      stars(millis() / 25);
      float q = rockZ * rockZ;
      int w = 3 + q * 16;
      box3d(64 + rockX * q - w / 2, 36 + rockY * q - w / 2, w, w);
      int x = 64 + shipX, y = 36 + shipY;
      oled.drawTriangle(x, y - 3, x - 11, y + 5, x + 11, y + 5);
      oled.drawLine(x - 5, y + 7, x + 5, y + 7);
    } else if (app == FLAPPY) {
      box3d(pipeX, 16, 9, max(1, gapY - 13 - 16));
      box3d(pipeX, gapY + 13, 9, max(1, 63 - gapY - 13));
      oled.drawDisc(24, (int)birdY, 3);
      oled.drawLine(20, (int)birdY, 16, (int)birdY - (birdV < 0 ? 4 : -2));
    } else {
      oled.drawLine(56, 14, 0, 63);
      oled.drawLine(72, 14, 127, 63);
      for (int i = 0; i < 4; i++) {            // moving road stripes
        float q = ((millis() / 4 + i * 100) % 400) / 400.0;
        int y = 14 + q * q * 49, len2 = 1 + q * 6;
        oled.drawLine(62 - q * q * 18, y, 62 - q * q * 20, y + len2);
        oled.drawLine(66 + q * q * 18, y, 66 + q * q * 20, y + len2);
      }
      float q = (carY - 10) / 54.0;
      int w = 4 + q * q * 18;
      car(64 + (carLane - 1) * q * q * 40, 18 + q * q * 36, w + 4);
      car(64 + (lane - 1) * 40, 59, 28);
    }
    unsigned long boom = millis() - overAt;
    if (over && boom < 700) {
      for (int i = 0; i < 12; i++) {
        float ang = i * PI / 6;
        int d = boom / 12 + (i % 3) * 3;
        oled.drawBox(64 + d * cos(ang), 36 + d * sin(ang) * 0.6, 2, 2);
      }
      cube(64, 36, 4 + boom / 60.0, boom / 90.0, boom / 130.0);
    } else if (over) {
      oled.setDrawColor(0); oled.drawBox(10, 20, 108, 28); oled.setDrawColor(1);
      center("GAME OVER", 32);
      center("Press to replay", 45);
    }
    oled.sendBuffer();
    return;
  }

  if (app == CUBE) {
    cube(64, 32, 22, (atan2(tiltX, tiltZ) - zeroRoll) * TILT_X + 0.5,
         (atan2(tiltY, tiltZ) - zeroPitch) * TILT_Y + 0.4);
    oled.sendBuffer();
    return;
  }
  if (app == HOME) { drawMap(); oled.sendBuffer(); return; }

  if (app == SCORES) {
    cube(9, 6, 4, millis() / 300.0, 0.5);
    cube(119, 6, 4, -millis() / 300.0, 0.5);
    center("HIGH SCORES", 10);
    const int g[] = {SPACE, DODGE, FLAPPY, SNAKE};
    for (int i = 0; i < 4; i++) {
      char line[24];
      snprintf(line, sizeof(line), "%-13s %d", ITEMS[g[i]], best[g[i]]);
      oled.drawStr(4, 24 + i * 12, line);
    }
    oled.sendBuffer();
    return;
  }

  DateTime n = nowT();
  if (app == CLOCK) {
    const char *d[] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                       "Thursday", "Friday", "Saturday"};
    snprintf(top, sizeof(top), "%.3s %s %s", d[n.dayOfTheWeek()],
             netOk ? "TIME OK" : "", alarmOn ? "[AL]" : "");
    snprintf(big, sizeof(big), "%02d:%02d", n.hour(), n.minute());
    snprintf(small, sizeof(small), "%02d/%02d/%04d  :%02d",
             n.day(), n.month(), n.year(), n.second());
  } else {
    strcpy(top, ITEMS[app]);
    strcpy(small, "Press   Hold: back");
  }

  if (app == ALARM || app == SETTIME) {
    snprintf(big, sizeof(big), "%02d:%02d", valH, valM);
    if (step_ == 2) strcpy(big, alarmOn ? "ON" : "OFF");
    strcpy(small, step_ == 0 ? "Turn: hour, press" : step_ == 1 ?
           "Turn: minute, press" : "Turn: on/off, press");
  } else if (app == GPSINFO) {
    bool fix = gps.location.isValid();
    if (!fix) snprintf(small, sizeof(small), "%s", gps.charsProcessed() < 10
                       ? "No data: check wire" : "Searching, go outside");
    else if (step_ == 0) {
      snprintf(big, sizeof(big), "%.1f", gps.speed.kmph());
      snprintf(small, sizeof(small), "km/h   sats %d", (int)gps.satellites.value());
    } else if (step_ == 1) {
      snprintf(big, sizeof(big), "%.0fm", gps.altitude.meters());
      strcpy(small, "Height   (turn)");
    } else {
      snprintf(big, sizeof(big), "%.4f", gps.location.lat());
      snprintf(small, sizeof(small), "Long %.4f", gps.location.lng());
    }
  } else if (app == COMPASS) {
    if (gps.course.isValid() && gps.speed.kmph() > 2) {
      double a = radians(gps.course.deg());
      oled.drawEllipse(64, 34, 26, 15);
      oled.drawEllipse(64, 36, 26, 15);
      oled.drawLine(64, 34, 64 + 22 * sin(a), 34 - 12 * cos(a));
      oled.drawDisc(64 + 22 * sin(a), 34 - 12 * cos(a), 2);
      snprintf(small, sizeof(small), "Heading %s", TinyGPSPlus::cardinal(gps.course.deg()));
    } else strcpy(small, "Walk outside to use");
  } else if (app == CTRL) {
    strcpy(big, useTilt ? "TILT" : "KNOB");
    strcpy(small, "Turn to change");
  } else if (app == MUSIC) {
    strcpy(small, note < 0 ? "Press play  Turn pick" : "Playing...");
    strncpy(big, SONGS[song], sizeof(big) - 1);
    if (note >= 0)
      for (int i = 0; i < 16; i++)
        oled.drawBox(i * 8, 15 - random(2, 12) / 2, 6, random(1, 5));
  } else if (app == REACT) {
    if (step_ == 1) strcpy(big, "wait");
    else if (step_ == 2) strcpy(big, "GO!");
    else snprintf(big, sizeof(big), "%lums", reaction);
  } else if (app == STOPW) {
    unsigned long ms = swSaved + (swRun ? millis() - swStart : 0);
    snprintf(big, sizeof(big), "%02lu:%02lu.%lu",
             ms / 60000, ms / 1000 % 60, ms / 100 % 10);
    strcpy(small, "Press go  Turn reset");
  } else if (app == TIMER) {
    long left = tmRun ? (long)(tmEnd - millis()) / 1000 : timerMin * 60L;
    snprintf(big, sizeof(big), "%02ld:%02ld", left / 60, left % 60);
    strcpy(small, "Turn set  Press go");
  } else if (app == STEPS) {
    snprintf(big, sizeof(big), "%d", steps);
    strcpy(small, "Turn: reset");
  } else if (app == SPEED) {
    if (gps.location.isValid()) {
      snprintf(big, sizeof(big), "%.1f", gps.speed.kmph());
      strcpy(small, "km/h");
    } else strcpy(small, gps.charsProcessed() < 10 ? "No data: check wire"
                                                   : "Searching...");
  } else if (app == TRIP) {
    snprintf(big, sizeof(big), "%.2f", trip / 1000);
    strcpy(small, "km    Turn: reset");
  } else if (app == HOME) {
    if (homeLat == 0) strcpy(small, "Press: save home");
    else if (gps.location.isValid()) {
      double la = gps.location.lat(), ln = gps.location.lng();
      snprintf(big, sizeof(big), "%.0fm",
               TinyGPSPlus::distanceBetween(la, ln, homeLat, homeLng));
      snprintf(small, sizeof(small), "Home is %s", TinyGPSPlus::cardinal(
               TinyGPSPlus::courseTo(la, ln, homeLat, homeLng)));
    } else strcpy(small, "Waiting for GPS");
  } else if (app == WORLD) {
    const char *c[] = {"London", "Dubai", "Tokyo"};
    const long off[] = {-19800, -5400, 12600};
    DateTime w = n + TimeSpan(off[city]);
    snprintf(big, sizeof(big), "%02d:%02d", w.hour(), w.minute());
    snprintf(small, sizeof(small), "%s  (turn)", c[city]);
  } else if (app == LEVEL) {
    oled.drawCircle(64, 33, 17);
    oled.drawDisc(64 + constrain((int)(tiltX * 40), -14, 14),
                  33 + constrain((int)(tiltY * 40), -14, 14), 3);
  } else if (app == COUNTER) snprintf(big, sizeof(big), "%d", counter);
  else if (app == DICE) snprintf(big, sizeof(big), "%d", dice);
  else if (app == COIN) strcpy(big, heads ? "HEADS" : "TAILS");
  else if (app == TORCH) strcpy(big, light == 1 ? "ON" : "OFF");
  else if (app == DISCO) strcpy(big, light == 2 ? "ON" : "OFF");
  else if (app == SOS) strcpy(big, light == 3 ? "ON" : "OFF");
  else if (app == FLIP) {
    const char *o[] = {"Normal", "Upside", "Mirror"};
    strcpy(big, o[orient]);
    strcpy(small, "Turn until correct");
  }

  if (app == CLOCK && !timeOk) {
    strcpy(big, "--:--");
    strcpy(top, "Getting time...");
    strcpy(small, "Connect by Bluetooth");
  }
  if (app == CLOCK) stars(millis() / 60);
  if (ringing) strcpy(top, "RINGING! Press");
  oled.drawStr(0, 10, top);
  oled.drawStr(0, 62, small);
  oled.setFont(app == CLOCK && timeOk ? u8g2_font_logisoso32_tn : u8g2_font_logisoso24_tr);
  if (oled.getStrWidth(big) > 126) oled.setFont(u8g2_font_7x13B_tr);
  center(big, 49);
  oled.sendBuffer();
}

void readMotion() {
  Wire.beginTransmission(MPU);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(MPU, 6) != 6) return;
  float a[3];
  for (int i = 0; i < 3; i++) {
    int16_t v = Wire.read() << 8;
    v |= Wire.read();
    a[i] = v / 16384.0;
  }
  tiltZ += 0.25 * (a[2] - tiltZ);
  tiltX += 0.25 * (a[0] - tiltX);    // smooth out shaking
  tiltY += 0.25 * (a[1] - tiltY);
  float sum = a[0]*a[0] + a[1]*a[1] + a[2]*a[2];
  static bool high = false;
  static unsigned long last = 0;
  if (!high && sum > 1.56 && millis() - last > 300) { high = true; steps++; last = millis(); }
  if (sum < 1.1) high = false;
}

void updateLight() {
  static unsigned long last = 0;
  static int i = 0;
  if (millis() - last < 150) return;
  last = millis();
  int r = 0, g = 0, b = 0;
  if (light == 4) { r = ledR; g = ledG; b = ledB; }
  if (millis() < findUntil && (millis() / 300) % 2) r = g = b = 255;
  if (light == 1) r = g = b = 255;
  if (light == 2) { r = random(80); g = random(80); b = random(80); }
  if (light == 3) {
    const char *s = "10101000111011101110001010100000000";
    if (s[i] == '1') r = 100;
    i = (i + 1) % strlen(s);
  }
  rgbLedWrite(RGB_PIN, r, g, b);
}

#define SERVICE_ID "7b1e0001-5c2a-4f6e-9a3d-1c2b3a4d5e6f"
#define COMMAND_ID "7b1e0002-5c2a-4f6e-9a3d-1c2b3a4d5e6f"
#define STATUS_ID  "7b1e0003-5c2a-4f6e-9a3d-1c2b3a4d5e6f"
BLECharacteristic *statusChar;
char inbox[64];
volatile bool hasCommand = false;
bool unlocked = false;

class OnWrite : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *ch) {
    if (hasCommand) return;
    strlcpy(inbox, ch->getValue().c_str(), sizeof(inbox));
    hasCommand = true;
  }
};
class OnLink : public BLEServerCallbacks {
  void onDisconnect(BLEServer *server) {
    unlocked = false;
    BLEDevice::startAdvertising();
  }
};

void startBluetooth() {
  BLEDevice::init("NOVA-Watch");
  BLEServer *server = BLEDevice::createServer();
  server->setCallbacks(new OnLink());
  BLEService *service = server->createService(SERVICE_ID);
  BLECharacteristic *cmd = service->createCharacteristic(
      COMMAND_ID, BLECharacteristic::PROPERTY_WRITE);
  cmd->setCallbacks(new OnWrite());
  statusChar = service->createCharacteristic(
      STATUS_ID, BLECharacteristic::PROPERTY_READ);
  service->start();
  BLEDevice::getAdvertising()->addServiceUUID(SERVICE_ID);
  BLEDevice::startAdvertising();
}

void runCommand(String c) {
  if (c.startsWith("pin:")) { unlocked = c.substring(4) == "1234"; return; }
  if (!unlocked) return;
  if (c.startsWith("time:")) {
    setClock(DateTime((uint32_t)strtoul(c.c_str() + 5, NULL, 10)));
    manual = true;
    netOk = true;
  }
  else if (c.startsWith("msg:")) {
    message = c.substring(4);
    messageAt = millis();
    tone(BUZZER, 2500, 300);
  }
  else if (c == "find") findUntil = millis() + 8000;
  else if (c.startsWith("rgb:")) {
    long v = strtol(c.c_str() + 4, NULL, 16);
    ledR = v >> 16; ledG = v >> 8; ledB = v;
    light = 4;
  }
  else if (c == "rgboff") light = 0;
  else if (c.startsWith("alarm:")) {
    int h, m, on;
    if (sscanf(c.c_str(), "alarm:%d:%d:%d", &h, &m, &on) == 3) {
      alarmH = constrain(h, 0, 23);
      alarmM = constrain(m, 0, 59);
      alarmOn = on;
      prefs.putInt("h", alarmH);
      prefs.putInt("m", alarmM);
      prefs.putBool("on", alarmOn);
    }
  }
  else if (ringing) ringing = false;
  else if (c == "left") turned(-1);
  else if (c == "right") turned(1);
  else if (c == "press") press();
  else if (c == "back") { note = -1; app = MENU; }
  else if (c.startsWith("open:")) {
    int a = c.substring(5).toInt();
    for (int i = 0; i < SHOWN; i++)
      if (SHOW[i] == a) { note = -1; sel = i; openApp(a); }
  }
}

void updateStatus() {
  DateTime n = nowT();
  char t[200];
  snprintf(t, sizeof(t), "%s\n%02d:%02d:%02d\nHigh scores: Space %d, Car %d, Flappy %d, Snake %d",
           unlocked ? "Connected" : "Wrong PIN", n.hour(), n.minute(), n.second(),
           best[SPACE], best[DODGE], best[FLAPPY], best[SNAKE]);
  String out = t;
  if (gps.location.isValid())
    out += "\nGPS " + String(gps.location.lat(), 5) + ", " + String(gps.location.lng(), 5);
  else out += "\nGPS: no location yet";
  statusChar->setValue(out.c_str());
}

void setup() {
  pinMode(ENC_CLK, INPUT_PULLUP);
  pinMode(ENC_DT, INPUT_PULLUP);
  pinMode(ENC_SW, INPUT_PULLUP);
  pinMode(BUZZER, OUTPUT);
  attachInterrupt(ENC_CLK, onTurn, CHANGE);
  attachInterrupt(ENC_DT, onTurn, CHANGE);
  Wire.begin(8, 9);
  Wire.setTimeOut(50);
  randomSeed(esp_random());

  prefs.begin("watch");
  alarmH = prefs.getInt("h", 7);
  alarmM = prefs.getInt("m", 0);
  alarmOn = prefs.getBool("on", false);
  orient = prefs.getInt("rot", 0);
  homeLat = prefs.getDouble("lat", 0);
  homeLng = prefs.getDouble("lng", 0);
  oled.begin();
  applyScreen();
  oled.setContrast(255);
  for (int g = 0; g < COUNT; g++)
    best[g] = prefs.getInt(("hi" + String(g)).c_str(), 0);
  startup();
  startBluetooth();

  rtcOk = rtc.begin();
  DateTime start(F(__DATE__), F(__TIME__));
  String built = String(__DATE__) + __TIME__;
  if (prefs.getString("built") != built) timeOk = true;   // just uploaded
  else if (rtcOk && !rtc.lostPower() && rtc.now().isValid()) {
    start = rtc.now();
    timeOk = true;
  }
  prefs.putString("built", built);
  baseUnix = start.unixtime();
  baseMs = millis();
  if (rtcOk && timeOk) rtc.adjust(start);
  useTilt = false;                       // knob controls

  Wire.beginTransmission(MPU);
  Wire.write(0x6B);
  Wire.write(0);
  Wire.endTransmission();
  Serial1.begin(9600, SERIAL_8N1, GPS_RX, GPS_TX);
  tone(BUZZER, 2000, 200);
}

void loop() {
  while (Serial1.available()) gps.encode(Serial1.read());
  if (hasCommand) { runCommand(String(inbox)); hasCommand = false; }
  static unsigned long statusAt = 0, findAt = 0;
  if (millis() - statusAt > 1000) { statusAt = millis(); updateStatus(); }
  if (millis() < findUntil && millis() - findAt > 300) {
    findAt = millis();
    tone(BUZZER, 3000, 150);
  }
  readControls();
  if (isGame(app)) updateGame();
  updateLight();

  static unsigned long noteAt = 0, noteFor = 0;
  if (note >= 0 && millis() - noteAt >= noteFor) {
    Note x = note < 32 ? TUNE[song][note] : Note{0, 0};
    if (x.d == 0) note = -1;
    else {
      noteAt = millis();
      noteFor = x.d * 170;
      tone(BUZZER, x.f * 2, noteFor - 30);   // higher is louder
      note++;
    }
  } else if (note < 0) noteFor = 0;

  // remember where you walked
  if (gps.location.isValid() && (trailN == 0 || TinyGPSPlus::distanceBetween(
        gps.location.lat(), gps.location.lng(),
        trailLat[last_], trailLng[last_]) > 10)) {
    static int next = 0;
    last_ = next;
    trailLat[next] = gps.location.lat();
    trailLng[next] = gps.location.lng();
    next = (next + 1) % 60;
    if (trailN < 60) trailN++;
  }

  if (app == REACT && step_ == 1 && millis() >= goTime) {
    step_ = 2; goTime = millis(); tone(BUZZER, 3000, 80);
  }
  if (tmRun && (long)(millis() - tmEnd) >= 0) { tmRun = false; ringing = true; }

  if (gps.location.isUpdated() && gps.location.isValid()) {
    double la = gps.location.lat(), ln = gps.location.lng();
    if (lastLat != 0 && gps.speed.kmph() > 2)
      trip += TinyGPSPlus::distanceBetween(lastLat, lastLng, la, ln);
    lastLat = la; lastLng = ln;
  }
  static bool synced = false;
  if (!synced && !manual && gps.date.isValid() && gps.time.isValid()
      && gps.location.isValid() && gps.date.year() >= 2026) {
    DateTime utc(gps.date.year(), gps.date.month(), gps.date.day(),
                 gps.time.hour(), gps.time.minute(), gps.time.second());
    setClock(utc + TimeSpan(0, 5, 30, 0));
    synced = true;
  }

  static unsigned long lastMotion = 0;
  if (millis() - lastMotion >= 20) { lastMotion = millis(); readMotion(); }

  if (millis() - tick >= 50) {
    tick = millis();
    DateTime n = nowT();
    if (timeOk && alarmOn && n.hour() == alarmH && n.minute() == alarmM && n.day() != lastDay) {
      lastDay = n.day();
      ringing = true;
    }
    draw();
  }
  static unsigned long beep = 0;
  if (ringing && millis() - beep > 600) { beep = millis(); tone(BUZZER, 2000, 300); }
}
