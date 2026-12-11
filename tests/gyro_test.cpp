#include <cctype>
#include <cstdlib>
#include <iostream>
#include <string>

#include <EEPROM.h>
#include <MPU6050_tockn.h>
#include <Servo.h>
#include "cheesehead_timer.h"
#include "gyro.h"

param TimerSetup = {};
Servo esc;
unsigned long currentMillis = 0;
bool run_state = true;
speed_state ispeed_state = WAIT;
extern bool PitchEX;
extern bool YawEX;
extern bool YawLOW;
FakeWire Wire;
FakeEEPROM EEPROM;
FakeSerial Serial;

static int ds3State = HIGH;

unsigned long millis()
{
  return currentMillis;
}

int digitalRead(int)
{
  return ds3State;
}

void digitalWrite(int, int) {}
void delay(unsigned long duration) { currentMillis += duration; }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(); }

void String::trim()
{
  const std::string whitespace = " \t\r\n";
  const std::size_t first = value_.find_first_not_of(whitespace);
  if (first == std::string::npos)
  {
    value_.clear();
    return;
  }
  value_ = value_.substr(first, value_.find_last_not_of(whitespace) - first + 1);
}

bool String::equalsIgnoreCase(const char *value) const
{
  if (value_.size() != std::string(value).size()) return false;
  for (std::size_t i = 0; i < value_.size(); ++i)
  {
    if (std::tolower(static_cast<unsigned char>(value_[i])) !=
        std::tolower(static_cast<unsigned char>(value[i])))
      return false;
  }
  return true;
}

bool String::startsWith(const char *value) const
{
  return value_.compare(0, std::string(value).size(), value) == 0;
}

unsigned int String::length() const
{
  return static_cast<unsigned int>(value_.size());
}

const char *String::c_str() const
{
  return value_.c_str();
}

void setSpeedState(speed_state newState)
{
  ispeed_state = newState;
}

static void expectEqual(const char *name, long expected, long actual)
{
  if (expected == actual) return;
  std::cerr << name << ": expected " << expected << ", got " << actual << '\n';
  std::exit(EXIT_FAILURE);
}

static int currentZ = 0;

static void advanceSample(int x, int y, int z)
{
  currentMillis += 100;
  currentZ = z;
  setMockAngles(x, y, z);
  processGyroSafety();
}

// Rotates the yaw (Z) axis one degree per sample; negative values rotate backwards.
static void rotateYaw(int degrees)
{
  const int step = degrees < 0 ? -1 : 1;
  for (int i = 0; i < abs(degrees); ++i)
  {
    advanceSample(0, 0, ((currentZ + step) % 360 + 360) % 360);
  }
}

static void holdSamples(int x, int count)
{
  for (int i = 0; i < count; ++i) advanceSample(x, 0, currentZ);
}

static void testConfiguredYawAxisCountsWholeLaps()
{
  TimerSetup.LapLimit = 0;
  ispeed_state = ARMED;
  run_state = true;
  setMockMPU(true);
  setMockAngles(0, 0, 0);
  currentMillis = 100;
  processGyroSafety();

  const int lapsToSimulate = 3;
  for (byte yawAxis = 0; yawAxis < 3; ++yawAxis)
  {
    TimerSetup.axisYaw = yawAxis;
    TimerSetup.axisPitch = (yawAxis + 1) % 3;
    TimerSetup.axisRoll = (yawAxis + 2) % 3;
    TimerSetup.LapCount = 0;
    advanceSample(0, 0, 0);

    for (int degree = 1; degree <= lapsToSimulate * 360; ++degree)
    {
      int rawAngles[3] = {0, 0, 0};
      rawAngles[yawAxis] = degree % 360;
      advanceSample(rawAngles[0], rawAngles[1], rawAngles[2]);
    }

    expectEqual("configured yaw-axis rotations count tenths of laps",
                lapsToSimulate * 10, static_cast<long>(TimerSetup.LapCount));
  }
}

static void testReverseRotationAndPartialLapsCount()
{
  TimerSetup.LapLimit = 0;
  TimerSetup.LapCount = 0;
  ispeed_state = ARMED;
  run_state = true;
  ds3State = HIGH;

  rotateYaw(-360);
  expectEqual("one reverse lap counts ten tenths", 10, static_cast<long>(TimerSetup.LapCount));

  rotateYaw(30);
  expectEqual("less than 36 degrees does not count", 10, static_cast<long>(TimerSetup.LapCount));
  rotateYaw(-30);
  expectEqual("back-and-forth motion does not count", 10, static_cast<long>(TimerSetup.LapCount));

  rotateYaw(36);
  expectEqual("36 degrees counts exactly one tenth", 11, static_cast<long>(TimerSetup.LapCount));
}

static void testLapLimitBurpAndShutdown()
{
  TimerSetup.LapCount = 0;
  TimerSetup.LapLimit = 50; // 5.0 laps, BURP one lap earlier at 4.0
  ispeed_state = FLY;
  run_state = true;
  ds3State = LOW; // disables flight yaw checks so only the lap logic is exercised

  rotateYaw(39 * 36);
  expectEqual("no BURP before one lap from the limit", FLY, ispeed_state);

  rotateYaw(36);
  expectEqual("BURP one lap before the limit", BURP, ispeed_state);
  expectEqual("BURP keeps the motor running", 1, run_state);

  rotateYaw(9 * 36);
  expectEqual("motor still running just below the limit", 1, run_state);

  rotateYaw(36);
  expectEqual("lap count reaches the limit", 50, static_cast<long>(TimerSetup.LapCount));
  expectEqual("reaching the lap limit shuts the motor down", 0, run_state);

  TimerSetup.LapLimit = 0;
  ds3State = HIGH;
  ispeed_state = ARMED;
  run_state = true;
}

static void testExcessiveYawFaultOnZAxis()
{
  TimerSetup.YawRateExThresh = 20;
  TimerSetup.PitchExThresh = 40;
  ispeed_state = ARMED;
  advanceSample(0, 0, 30);

  ispeed_state = FLY;
  run_state = true;
  ds3State = HIGH;
  advanceSample(0, 0, 30);
  advanceSample(0, 0, 33);
  advanceSample(0, 0, 36);

  expectEqual("excessive Z-axis yaw sets YawEX", 1, YawEX);
  expectEqual("excessive yaw clears run state", 0, run_state);
}

static void testLowYawFaultOnZAxis()
{
  ispeed_state = ARMED;
  for (int z = 35; z >= 0; --z)
  {
    advanceSample(0, 0, z);
  }

  ispeed_state = FLY;
  run_state = true;
  ds3State = HIGH;
  for (int sample = 0; sample < 5; ++sample)
  {
    advanceSample(0, 0, 0);
  }

  expectEqual("low Z-axis yaw sets YawLOW", 1, YawLOW);
  expectEqual("low yaw clears run state", 0, run_state);
}

static void testExcessivePitchFaultOnXAxis()
{
  TimerSetup.PitchExThresh = 5;
  ispeed_state = ARMED;
  run_state = true;
  advanceSample(0, 0, 0);
  advanceSample(6, 0, 0);
  advanceSample(12, 0, 0);

  expectEqual("excessive X-axis pitch sets PitchEX", 1, PitchEX);
  expectEqual("excessive pitch clears run state", 0, run_state);
}

static void testPitchSpikeAndHysteresis()
{
  TimerSetup.PitchExThresh = 5;
  ispeed_state = ARMED;
  run_state = true;
  holdSamples(0, 6); // settle and clear any earlier pitch fault
  expectEqual("pitch fault cleared before test", 0, PitchEX);
  run_state = true;

  holdSamples(10, 1);
  holdSamples(10, 1);
  expectEqual("a single pitch spike does not fault", 0, PitchEX);
  expectEqual("a single pitch spike keeps the motor running", 1, run_state);

  holdSamples(14, 1);
  holdSamples(18, 1);
  holdSamples(22, 1);
  expectEqual("steady changes below the threshold do not fault", 0, PitchEX);

  holdSamples(22, 1);
  holdSamples(28, 1);
  holdSamples(34, 1);
  expectEqual("two consecutive pitch jumps fault", 1, PitchEX);
  expectEqual("pitch fault stops the motor", 0, run_state);

  holdSamples(34, 4);
  expectEqual("pitch fault holds for four safe samples", 1, PitchEX);
  holdSamples(34, 1);
  expectEqual("pitch fault clears after five safe samples", 0, PitchEX);

  run_state = true;
}

static void testYawFaultsOnlyApplyDuringTakeoffAndFly()
{
  ispeed_state = ARMED;
  run_state = true;
  ds3State = HIGH;
  advanceSample(0, 0, 100);
  rotateYaw(30);
  rotateYaw(30);
  rotateYaw(30);
  expectEqual("fast yaw is ignored before takeoff", 0, YawEX);
  expectEqual("fast yaw before takeoff keeps run state", 1, run_state);
}

static void testFlightSwitchDisablesYawFaults()
{
  ispeed_state = FLY;
  run_state = true;
  ds3State = LOW;
  advanceSample(0, 0, 100);
  advanceSample(0, 0, 130);
  advanceSample(0, 0, 160);
  advanceSample(0, 0, 190);
  expectEqual("DS3 low disables excessive-yaw cutoff in FLY", 0, YawEX);
  expectEqual("DS3 low keeps the motor running in FLY", 1, run_state);

  ds3State = HIGH;
  ispeed_state = ARMED;
  advanceSample(0, 0, 190);
}

static void testTakeoffWatchdogFaults()
{
  ispeed_state = ARMED;
  run_state = true;
  ds3State = HIGH;
  advanceSample(0, 0, 100);

  ispeed_state = TAKEOFF;
  for (int i = 0; i < 49; ++i) rotateYaw(1);
  expectEqual("slow takeoff does not fault before the limit", 0, YawEX);
  expectEqual("motor runs before the takeoff limit", 1, run_state);

  rotateYaw(1);
  expectEqual("takeoff exceeding 50 samples faults", 1, YawEX);
  expectEqual("takeoff watchdog stops the motor", 0, run_state);

  ispeed_state = ARMED;
  run_state = true;
}

int main()
{
  testConfiguredYawAxisCountsWholeLaps();
  testReverseRotationAndPartialLapsCount();
  testLapLimitBurpAndShutdown();
  testExcessiveYawFaultOnZAxis();
  testLowYawFaultOnZAxis();
  testExcessivePitchFaultOnXAxis();
  testPitchSpikeAndHysteresis();
  testYawFaultsOnlyApplyDuringTakeoffAndFly();
  testFlightSwitchDisablesYawFaults();
  testTakeoffWatchdogFaults();
  std::cout << "All gyro tests passed (laps, lap limit, excessive yaw, low yaw, excessive pitch, crash detection).\n";
  return EXIT_SUCCESS;
}
