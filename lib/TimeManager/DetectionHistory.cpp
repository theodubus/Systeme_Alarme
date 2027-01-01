#include "DetectionHistory.h"

DetectionHistory motionHistory;

void DetectionHistory::addEvent(const String& event, time_t at) {
  // Si historique plein, décaler tous les événements
  if (historyCount >= MAX_HISTORY) {
    for (int i = 0; i < MAX_HISTORY - 1; i++) {
      history[i] = history[i + 1];
    }
    historyCount = MAX_HISTORY - 1;
  }
  
  // Ajouter le nouvel événement
  history[historyCount].timestamp = formatTime(at);
  history[historyCount].event = event;
  history[historyCount].rawTime = at;
  historyCount++;
}

String DetectionHistory::getHistoryJSON() {
  String json;
  
  for (int i = 0; i < historyCount; i++) {
    if (i > 0) json += ",";
    json += "{\"ts\":\"" + history[i].timestamp + "\",\"e\":\"" + history[i].event + "\",\"t\":" + String((long)history[i].rawTime) + "}";
  }
  
  return json;
}

DetectionEvent DetectionHistory::getEvent(int index) {
  if (index >= 0 && index < historyCount) return history[index];
  DetectionEvent empty;
  empty.timestamp = "";
  empty.event = "";
  empty.rawTime = 0;
  return empty;
}

int DetectionHistory::getCount() {
  return historyCount;
}
