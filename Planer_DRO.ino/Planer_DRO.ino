#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>
#include <AccelStepper.h>
#include <Preferences.h>

// --- PIN DEFINITIONS ---
#define TOUCH_CS 21
#define STEP_PIN 25
#define DIR_PIN 26

// Rotary Encoder Pins (Bare EC11)
#define ENC_CLK 32
#define ENC_DT 33
#define ENC_SW 27

// Limit Switch & E-Stop Pins
#define LIMIT_LOWER_PIN 13
#define LIMIT_UPPER_PIN 16
#define ESTOP_PIN 36                      // Requires external 10k pull-up to 3V3
const bool ENABLE_LIMIT_SWITCHES = false; // Set true when limit switches are wired
const bool ENABLE_ESTOP = false;           // Active for GPIO 36 E-Stop monitoring

// --- CALIBRATION & SOFT LIMITS ---
const float STEPS_PER_INCH = 25600.0; // 1600 pulses/rev (1/8) * 16 TPI
const float BACKLASH_OFFSET = 0.050;  // Always approach target from above
const float DEFAULT_SOFT_MIN = 0.180; // Safe floor above DW735's 0.125" hard stop
const float DEFAULT_SOFT_MAX = 6.000; // Maximum cutterhead travel (inches)

float softMinInches = DEFAULT_SOFT_MIN;
float softMaxInches = DEFAULT_SOFT_MAX;
bool softLimitsActive = false;

TFT_eSPI tft = TFT_eSPI();
XPT2046_Touchscreen ts(TOUCH_CS);
AccelStepper stepper(AccelStepper::DRIVER, STEP_PIN, DIR_PIN);
Preferences prefs;

// Dual-Core Shared Variables
portMUX_TYPE stepperMux = portMUX_INITIALIZER_UNLOCKED;
volatile long sharedTargetSteps = 0;
volatile bool lowerLimitHit = false;
volatile bool upperLimitHit = false;
volatile bool estopHit = false;

bool needsSave = false;
bool lastSavedVisualState = true;
unsigned long lastMoveTime = 0;
unsigned long lastDRODraw = 0;
long lastDrawnSteps = -999999;
bool lastLowerAlert = false;
bool lastUpperAlert = false;
bool lastEstopAlert = false;
bool lastSoftLimState = false;

// UI Screen & Keypad Mode State
int currentScreen = 0;
int keypadMode = 1;
String inputBuffer = "";

// Rotary Encoder State-Table Variables
volatile int encDelta = 0;
volatile uint8_t encState = 0;
volatile int8_t encSubSteps = 0;
float encStepInches = 0.005;
bool encMovedUp = false;
bool encNeedsSettle = false;
unsigned long lastEncTurnTime = 0;
unsigned long lastEncBtnTime = 0;

struct Button {
  int x, y, w, h;
  const char* label;
  uint16_t color;
  float value;
  int action;
};

Button buttons[] = {
  {10,  95, 95, 40, "-1/32\"", TFT_BLUE, -0.03125, 1},
  {112, 95, 95, 40, "-1/64\"", TFT_BLUE, -0.015625, 1},
  {215, 95, 95, 40, "+1/16\"", TFT_DARKGREEN, 0.0625, 1},

  {10,  142, 70, 40, "3/4\"", TFT_NAVY, 0.750, 2},
  {86,  142, 70, 40, "1/2\"", TFT_NAVY, 0.500, 2},
  {162, 142, 70, 40, "1/4\"", TFT_NAVY, 0.250, 2},
  {238, 142, 72, 40, "+1/4\"", TFT_DARKGREEN, 0.250, 1},

  {10,  190, 95, 42, "CALIB", TFT_ORANGE, 0.0, 3},
  {112, 190, 95, 42, "ZERO", TFT_MAROON, 0.0, 4},
  {215, 190, 95, 42, "GOTO", TFT_PURPLE, 0.0, 5}
};
const int numButtons = sizeof(buttons) / sizeof(buttons[0]);

struct KeyBtn {
  int x, y, w, h;
  const char* label;
  uint16_t color;
};

KeyBtn keys[] = {
  {10,  55, 70, 40, "1", TFT_DARKGREY},
  {86,  55, 70, 40, "2", TFT_DARKGREY},
  {162, 55, 70, 40, "3", TFT_DARKGREY},
  {240, 55, 70, 40, "CLR", TFT_MAROON},

  {10,  100, 70, 40, "4", TFT_DARKGREY},
  {86,  100, 70, 40, "5", TFT_DARKGREY},
  {162, 100, 70, 40, "6", TFT_DARKGREY},
  {240, 100, 70, 40, "DEL", TFT_ORANGE},

  {10,  145, 70, 40, "7", TFT_DARKGREY},
  {86,  145, 70, 40, "8", TFT_DARKGREY},
  {162, 145, 70, 40, "9", TFT_DARKGREY},
  {240, 145, 70, 85, "GO", TFT_DARKGREEN},

  {10,  190, 70, 40, ".", TFT_NAVY},
  {86,  190, 70, 40, "0", TFT_DARKGREY},
  {162, 190, 70, 40, "ESC", TFT_RED}
};
const int numKeys = sizeof(keys) / sizeof(keys[0]);
// --- CORE 0: STEPPER + LIMIT + E-STOP MONITOR ---
void stepperTask(void *pvParameters) {
  for (;;) {
    bool estopTripped = ENABLE_ESTOP && (digitalRead(ESTOP_PIN) == HIGH);
    bool lowTripped = ENABLE_LIMIT_SWITCHES && (digitalRead(LIMIT_LOWER_PIN) == HIGH);
    bool highTripped = ENABLE_LIMIT_SWITCHES && (digitalRead(LIMIT_UPPER_PIN) == HIGH);

    portENTER_CRITICAL(&stepperMux);
    estopHit = estopTripped;
    lowerLimitHit = lowTripped;
    upperLimitHit = highTripped;

    long curPos = stepper.currentPosition();
    long tgtPos = sharedTargetSteps;

    if (estopTripped) {
      sharedTargetSteps = curPos;
      stepper.moveTo(curPos);
      stepper.setSpeed(0);
    } else if (lowTripped && tgtPos < curPos) {
      sharedTargetSteps = curPos;
      stepper.moveTo(curPos);
      stepper.setSpeed(0);
    } else if (highTripped && tgtPos > curPos) {
      sharedTargetSteps = curPos;
      stepper.moveTo(curPos);
      stepper.setSpeed(0);
    } else if (stepper.targetPosition() != tgtPos) {
      stepper.moveTo(tgtPos);
    }

    bool moving = !estopTripped && stepper.run();
    portEXIT_CRITICAL(&stepperMux);

    if (!moving) {
      vTaskDelay(1);
    }
  }
}

void IRAM_ATTR readEncoderISR() {
  static const int8_t table[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
  };
  uint8_t clk = digitalRead(ENC_CLK);
  uint8_t dt  = digitalRead(ENC_DT);
  encState = ((encState << 2) | (clk << 1) | dt) & 0x0F;
  encSubSteps += table[encState];

  if (encSubSteps >= 4) {
    encDelta++;
    encSubSteps = 0;
  } else if (encSubSteps <= -4) {
    encDelta--;
    encSubSteps = 0;
  }
}

long getCurrentStepsSafe() {
  portENTER_CRITICAL(&stepperMux);
  long pos = stepper.currentPosition();
  portEXIT_CRITICAL(&stepperMux);
  return pos;
}

long getDistanceToGoSafe() {
  portENTER_CRITICAL(&stepperMux);
  long dist = stepper.distanceToGo();
  portEXIT_CRITICAL(&stepperMux);
  return dist;
}

void updateStatusHeader(bool force = false) {
  if (currentScreen != 0) return;
  bool isSaved = !needsSave;
  bool lowAlert = lowerLimitHit;
  bool highAlert = upperLimitHit;
  bool eAlert = estopHit;

  if (!force && isSaved == lastSavedVisualState &&
      lowAlert == lastLowerAlert && highAlert == lastUpperAlert &&
      eAlert == lastEstopAlert && softLimitsActive == lastSoftLimState) return;

  lastSavedVisualState = isSaved;
  lastLowerAlert = lowAlert;
  lastUpperAlert = highAlert;
  lastEstopAlert = eAlert;
  lastSoftLimState = softLimitsActive;

  tft.fillRect(10, 9, 145, 16, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(12, 12);
  if (eAlert) {
    tft.setTextColor(TFT_RED, TFT_BLACK);
    tft.print("E-STOP ACTIVE!");
  } else if (lowAlert) {
    tft.setTextColor(TFT_RED, TFT_BLACK);
    tft.print("LOWER LIMIT TRIPPED!");
  } else if (highAlert) {
    tft.setTextColor(TFT_RED, TFT_BLACK);
    tft.print("UPPER LIMIT TRIPPED!");
  } else if (softLimitsActive) {
    tft.setTextColor(TFT_CYAN, TFT_BLACK);
    //tft.print("SLIM: ON (");
    tft.print("SOFT LIMIT: ON");
    //tft.print(softMinInches, 2);
    //tft.print("\")");
  } else {
    tft.setTextColor(TFT_YELLOW, TFT_BLACK);
    tft.print("SOFT LIMIT: OFF (UNCAL)");
  }

  tft.fillRect(156, 9, 62, 16, TFT_BLACK);
  if (isSaved) {
    tft.fillCircle(163, 15, 4, TFT_GREEN);
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.setCursor(171, 12);
    tft.print("SAVED");
  } else {
    tft.fillCircle(163, 15, 4, TFT_ORANGE);
    tft.setTextColor(TFT_ORANGE, TFT_BLACK);
    tft.setCursor(171, 12);
    tft.print("WAIT...");
  }
}

void updateEncStepLabel() {
  if (currentScreen != 0) return;
  tft.fillRect(220, 9, 90, 16, TFT_BLACK);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(224, 12);
  tft.print("JOG:");
  tft.print(encStepInches, 3);
  tft.print("\"");
}

void updateDRO(bool force = false) {
  if (currentScreen != 0) return;
  long currentSteps = getCurrentStepsSafe();
  if (!force && currentSteps == lastDrawnSteps) return;
  lastDrawnSteps = currentSteps;

  float currentInches = currentSteps / STEPS_PER_INCH;
  float currentMM = currentInches * 25.4;

  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setTextPadding(185);
  tft.setTextSize(4);
  tft.setCursor(14, 38);
  tft.print(currentInches, 4);
  tft.print("\"");

  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.setTextPadding(98);
  tft.setTextSize(2);
  tft.setCursor(208, 46);
  tft.print(currentMM, 2);
  tft.print("mm");
  tft.setTextPadding(0);
}
void drawMainUI() {
  currentScreen = 0;
  tft.fillScreen(TFT_BLACK);
  tft.drawRect(5, 5, 310, 80, TFT_DARKGREY);
  updateStatusHeader(true);
  updateEncStepLabel();

  for (int i = 0; i < numButtons; i++) {
    tft.fillRoundRect(buttons[i].x, buttons[i].y, buttons[i].w, buttons[i].h, 5, buttons[i].color);
    tft.drawRoundRect(buttons[i].x, buttons[i].y, buttons[i].w, buttons[i].h, 5, TFT_WHITE);
    tft.setTextColor(TFT_WHITE);
    tft.setTextSize(2);
    int textX = buttons[i].x + (buttons[i].w - strlen(buttons[i].label) * 12) / 2;
    int textY = buttons[i].y + (buttons[i].h - 16) / 2;
    tft.setCursor(textX, textY);
    tft.print(buttons[i].label);
  }
  updateDRO(true);
}

void updateKeypadDisplay() {
  tft.fillRect(12, 8, 296, 38, TFT_BLACK);
  if (inputBuffer.length() == 0) {
    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.setTextSize(2);
    tft.setCursor(18, 19);
    if (keypadMode == 2) {
      tft.print("CAL: Measured board...");
    } else {
      tft.print("GOTO: Target height...");
    }
  } else {
    tft.setTextColor(keypadMode == 2 ? TFT_ORANGE : TFT_CYAN, TFT_BLACK);
    tft.setTextSize(3);
    tft.setCursor(20, 15);
    tft.print(inputBuffer);
    tft.print("\"");
  }
}

void drawKeypadUI(int mode) {
  currentScreen = 1;
  keypadMode = mode;
  inputBuffer = "";
  tft.fillScreen(TFT_BLACK);
  tft.drawRect(10, 6, 300, 42, keypadMode == 2 ? TFT_ORANGE : TFT_WHITE);

  for (int i = 0; i < numKeys; i++) {
    const char* btnLabel = keys[i].label;
    uint16_t btnColor = keys[i].color;

    if (i == 11 && keypadMode == 2) {
      btnLabel = "SET";
      btnColor = TFT_ORANGE;
    }

    tft.fillRoundRect(keys[i].x, keys[i].y, keys[i].w, keys[i].h, 5, btnColor);
    tft.drawRoundRect(keys[i].x, keys[i].y, keys[i].w, keys[i].h, 5, TFT_WHITE);
    tft.setTextColor(TFT_WHITE);
    tft.setTextSize(2);
    int textX = keys[i].x + (keys[i].w - strlen(btnLabel) * 12) / 2;
    int textY = keys[i].y + (keys[i].h - 16) / 2;
    tft.setCursor(textX, textY);
    tft.print(btnLabel);
  }
  updateKeypadDisplay();
}

void moveWithBacklashComp(float targetInches) {
  if (estopHit) return;

  if (softLimitsActive) {
    if (targetInches < softMinInches) targetInches = softMinInches;
    if (targetInches > softMaxInches) targetInches = softMaxInches;
  }

  long newTarget = round(targetInches * STEPS_PER_INCH);
  long currentPos = getCurrentStepsSafe();

  needsSave = true;
  updateStatusHeader();

  if (newTarget > currentPos && !upperLimitHit && !estopHit) {
    float overshootInches = targetInches + BACKLASH_OFFSET;
    if (softLimitsActive && overshootInches > softMaxInches) {
      overshootInches = softMaxInches;
    }
    long overshoot = round(overshootInches * STEPS_PER_INCH);
    portENTER_CRITICAL(&stepperMux);
    sharedTargetSteps = overshoot;
    portEXIT_CRITICAL(&stepperMux);

    delay(5);
    while (getDistanceToGoSafe() != 0 && !estopHit) {
      updateDRO();
      updateStatusHeader();
      delay(80);
    }
  }

  if (!estopHit) {
    portENTER_CRITICAL(&stepperMux);
    sharedTargetSteps = newTarget;
    portEXIT_CRITICAL(&stepperMux);

    delay(5);
    while (getDistanceToGoSafe() != 0 && !estopHit) {
      updateDRO();
      updateStatusHeader();
      delay(80);
    }
  }

  updateDRO(true);
  updateStatusHeader(true);
  lastMoveTime = millis();
}

void setup() {
  pinMode(ENC_CLK, INPUT_PULLUP);
  pinMode(ENC_DT, INPUT_PULLUP);
  pinMode(ENC_SW, INPUT_PULLUP);
  pinMode(LIMIT_LOWER_PIN, INPUT_PULLUP);
  pinMode(LIMIT_UPPER_PIN, INPUT_PULLUP);
  pinMode(ESTOP_PIN, INPUT); // External 10k pull-up to 3V3 required

  attachInterrupt(digitalPinToInterrupt(ENC_CLK), readEncoderISR, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_DT), readEncoderISR, CHANGE);

  tft.init();
  tft.setRotation(1);
  ts.begin();
  ts.setRotation(1);
  //ts.setThreshold(200); // Lower threshold (default 400) for lighter, faster taps

  stepper.setMaxSpeed(4000);
  stepper.setAcceleration(2000);
  stepper.setMinPulseWidth(5);

  prefs.begin("dw735", false);
  long savedPos = prefs.getLong("pos", 0);
  softLimitsActive = prefs.getBool("slim_on", false);
  softMinInches = DEFAULT_SOFT_MIN;
  softMaxInches = DEFAULT_SOFT_MAX;
  stepper.setCurrentPosition(savedPos);
  sharedTargetSteps = savedPos;

  drawMainUI();

  disableCore0WDT();
  xTaskCreatePinnedToCore(
    stepperTask,
    "StepperTask",
    4096,
    NULL,
    2,
    NULL,
    0
  );
}

bool wasTouched = false;
unsigned long lastTouchTime = 0;

void loop() {
  if (currentScreen == 0 && (millis() - lastDRODraw > 80)) {
    lastDRODraw = millis();
    updateDRO();
    updateStatusHeader();
  }

  noInterrupts();
  int clicks = encDelta;
  encDelta = 0;
  interrupts();

  if (clicks != 0 && !estopHit) {
    portENTER_CRITICAL(&stepperMux);
    long newTarget = sharedTargetSteps + round(clicks * encStepInches * STEPS_PER_INCH);
    if (softLimitsActive) {
      long minSteps = round(softMinInches * STEPS_PER_INCH);
      long maxSteps = round(softMaxInches * STEPS_PER_INCH);
      if (newTarget < minSteps) newTarget = minSteps;
      if (newTarget > maxSteps) newTarget = maxSteps;
    }
    sharedTargetSteps = newTarget;
    portEXIT_CRITICAL(&stepperMux);

    if (clicks > 0) encMovedUp = true;
    encNeedsSettle = true;
    lastEncTurnTime = millis();
    needsSave = true;
    lastMoveTime = millis();
    updateStatusHeader();
  }

  if (encNeedsSettle && getDistanceToGoSafe() == 0 && (millis() - lastEncTurnTime > 400)) {
    encNeedsSettle = false;
    if (encMovedUp && !estopHit) {
      encMovedUp = false;
      moveWithBacklashComp(sharedTargetSteps / STEPS_PER_INCH);
    }
  }

  if (digitalRead(ENC_SW) == LOW && (millis() - lastEncBtnTime > 300)) {
    lastEncBtnTime = millis();
    encStepInches = (encStepInches > 0.002) ? 0.001 : 0.005;
    updateEncStepLabel();
  }

  if (needsSave && getDistanceToGoSafe() == 0 && (millis() - lastMoveTime > 2000)) {
    prefs.putLong("pos", getCurrentStepsSafe());
    needsSave = false;
    updateStatusHeader();
  }

  // --- POSITION-COMPENSATED TOUCH HANDLING ---
  TS_Point p = ts.getPoint();
  // Left side (p.x ~ 3746) triggers at z > 40; Right side (p.x ~ 613) triggers at z > 120
  int minZ = map(constrain(p.x, 613, 3746), 613, 3746, 120, 40);
  bool isTouched = (p.z > 5);

  if (!isTouched) {
    wasTouched = false;
  } else if (!wasTouched && getDistanceToGoSafe() == 0 && (millis() - lastTouchTime > 50)) {
    delay(10); // Let left-side resistive film settle before final read
    p = ts.getPoint();
    minZ = map(constrain(p.x, 613, 3746), 613, 3746, 120, 40);
    if (p.z <= 5) return;

    wasTouched = true;
    lastTouchTime = millis();

    int x = map(p.x, 613, 3746, 310, 10);
    int y = map(p.y, 515, 3531, 230, 10);



    if (currentScreen == 0) {
      if (x >= 5 && x <= 155 && y >= 5 && y <= 32) {
        softLimitsActive = !softLimitsActive;
        prefs.putBool("slim_on", softLimitsActive);
        updateStatusHeader(true);
        return;
      }

      float currentInches = getCurrentStepsSafe() / STEPS_PER_INCH;

      for (int i = 0; i < numButtons; i++) {
        if (x >= buttons[i].x && x <= (buttons[i].x + buttons[i].w) &&
            y >= buttons[i].y && y <= (buttons[i].y + buttons[i].h)) {

          if (buttons[i].action == 1) {
            moveWithBacklashComp(currentInches + buttons[i].value);
          } else if (buttons[i].action == 2) {
            moveWithBacklashComp(buttons[i].value);
          } else if (buttons[i].action == 3) {
            drawKeypadUI(2);
          } else if (buttons[i].action == 4) {
            portENTER_CRITICAL(&stepperMux);
            stepper.setCurrentPosition(0);
            sharedTargetSteps = 0;
            portEXIT_CRITICAL(&stepperMux);
            updateDRO(true);
            needsSave = true;
            lastMoveTime = millis();
            updateStatusHeader();
          } else if (buttons[i].action == 5) {
            drawKeypadUI(1);
          }
          break;
        }
      }
    } else if (currentScreen == 1) {
      for (int i = 0; i < numKeys; i++) {
        if (x >= keys[i].x && x <= (keys[i].x + keys[i].w) &&
            y >= keys[i].y && y <= (keys[i].y + keys[i].h)) {

          String lbl = String(keys[i].label);

          if (lbl == "CLR") {
            inputBuffer = "";
            updateKeypadDisplay();
          } else if (lbl == "DEL") {
            if (inputBuffer.length() > 0) {
              inputBuffer.remove(inputBuffer.length() - 1);
              updateKeypadDisplay();
            }
          } else if (lbl == "ESC") {
            drawMainUI();
          } else if (lbl == "GO") {
            if (inputBuffer.length() > 0) {
              float enteredVal = inputBuffer.toFloat();
              drawMainUI();
              if (keypadMode == 2) {
                long calSteps = round(enteredVal * STEPS_PER_INCH);
                portENTER_CRITICAL(&stepperMux);
                stepper.setCurrentPosition(calSteps);
                sharedTargetSteps = calSteps;
                portEXIT_CRITICAL(&stepperMux);

                softLimitsActive = true;
                prefs.putBool("slim_on", true);

                updateDRO(true);
                needsSave = true;
                lastMoveTime = millis();
                updateStatusHeader(true);
              } else {
                moveWithBacklashComp(enteredVal);
              }
            } else {
              drawMainUI();
            }
          } else if (lbl == ".") {
            if (inputBuffer.indexOf('.') == -1 && inputBuffer.length() < 6) {
              if (inputBuffer.length() == 0) inputBuffer = "0";
              inputBuffer += ".";
              updateKeypadDisplay();
            }
          } else {
            if (inputBuffer.length() < 6) {
              inputBuffer += lbl;
              updateKeypadDisplay();
            }
          }
          break;
        }
      }
    }
  }
}
