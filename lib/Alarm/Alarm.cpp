#include "Alarm.h"

typedef std::lock_guard<std::mutex> Lock;

static const AlarmDelays DEFAULT_DELAYS = {ENTRY_DELAY_DEFAULT_S, EXIT_DELAY_DEFAULT_S};

static bool validEntry(uint32_t s) { return s >= ENTRY_DELAY_MIN_S && s <= ENTRY_DELAY_MAX_S; }
static bool validExit(uint32_t s) { return s <= EXIT_DELAY_MAX_S; }

const char* alarmStateCode(AlarmState s) {
  switch (s) {
    case ARMED_CALM:      return "CALM";
    case MOTION_DETECTED: return "MOTION";
    case ALERT:           return "ALERT";
    case ARMING:          return "ARMING";
    default:              return "DISARMED";
  }
}

// Ce que la NVS garde d'un état
static uint8_t savedValue(AlarmState s) { return s == ARMING ? ARMED_CALM : s; }

Alarm::Alarm(AlarmStore& store, AlertOutput& output, EventFn onEvent)
    : store_(store), output_(output), onEvent_(onEvent), state_(DISARMED), delays_(DEFAULT_DELAYS),
      delayStartMs_(0), delayMs_(0) {}

void Alarm::begin(uint32_t nowMs) {
  Lock lock(mutex_);
  uint8_t saved = store_.load(DISARMED);
  if (saved <= ALERT) state_ = (AlarmState)saved;
  AlarmDelays d = store_.loadDelays(DEFAULT_DELAYS);
  delays_.entryS = validEntry(d.entryS) ? d.entryS : DEFAULT_DELAYS.entryS;
  delays_.exitS = validExit(d.exitS) ? d.exitS : DEFAULT_DELAYS.exitS;
  if (state_ == MOTION_DETECTED) startDelay(delays_.entryS, nowMs);  // relancé en entier
  output_.update(state_ == ALERT, nowMs);
}

void Alarm::update(bool motion, uint32_t nowMs) {
  Lock lock(mutex_);
  switch (state_) {
    case ARMING:
      // Un mouvement n'y compte pas ; s'il dure encore à la fin du délai, le tour suivant le prend en compte
      if (delayOver(nowMs)) setState(ARMED_CALM);
      break;

    case ARMED_CALM:
      if (motion) {
        startDelay(delays_.entryS, nowMs);
        setState(MOTION_DETECTED);
        emit("MOTION_START");
      }
      break;

    case MOTION_DETECTED:
      // La fin du mouvement n'arrête pas le délai : seul le désarmement l'arrête
      if (delayOver(nowMs)) {
        setState(ALERT);
        emit("ALERT_START");
      }
      break;

    default:
      break;
  }
  output_.update(state_ == ALERT, nowMs);
}

void Alarm::arm(uint32_t nowMs) {
  Lock lock(mutex_);
  if (state_ != DISARMED) return;
  startDelay(delays_.exitS, nowMs);
  setState(delays_.exitS ? ARMING : ARMED_CALM);
  emit("ALARM_ON");
}

void Alarm::disarm() {
  Lock lock(mutex_);
  if (state_ == DISARMED) return;
  if (state_ == MOTION_DETECTED) emit("MOTION_STOP");
  emit("ALARM_OFF");
  setState(DISARMED);
}

bool Alarm::setDelays(uint32_t entryS, uint32_t exitS) {
  Lock lock(mutex_);
  if (!validEntry(entryS) || !validExit(exitS)) return false;
  if (entryS == delays_.entryS && exitS == delays_.exitS) return true;  // rien à écrire
  delays_ = {entryS, exitS};
  store_.saveDelays(delays_);
  return true;
}

AlarmDelays Alarm::delays() const {
  Lock lock(mutex_);
  return delays_;
}

AlarmState Alarm::state() const {
  Lock lock(mutex_);
  return state_;
}

int Alarm::countdownSeconds(uint32_t nowMs) const {
  Lock lock(mutex_);
  if ((state_ != MOTION_DETECTED && state_ != ARMING) || delayOver(nowMs)) return 0;
  return (int)((delayMs_ - (nowMs - delayStartMs_)) / 1000);
}

void Alarm::startDelay(uint32_t seconds, uint32_t nowMs) {
  delayStartMs_ = nowMs;
  delayMs_ = seconds * 1000;
}

bool Alarm::delayOver(uint32_t nowMs) const { return nowMs - delayStartMs_ >= delayMs_; }

void Alarm::setState(AlarmState s) {
  uint8_t before = savedValue(state_);
  state_ = s;
  if (savedValue(s) != before) store_.save(savedValue(s));
}

void Alarm::emit(const char* event) {
  if (onEvent_) onEvent_(event);
}
