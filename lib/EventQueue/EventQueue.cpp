#include "EventQueue.h"

#include <stddef.h>
#include <string.h>

typedef std::lock_guard<std::mutex> Lock;

void EventQueue::begin(bool keep, uint32_t newSeries) {
  Lock lock(mutex_);
  if (keep && m_.check == computeCheck()) return;
  memset(&m_, 0, sizeof(m_));
  m_.series = newSeries;
  m_.check = computeCheck();
}

bool EventQueue::push(const char* event, uint32_t at) {
  Lock lock(mutex_);
  if (m_.count >= m_.CAPACITY) return false;
  append(event, at);
  return true;
}

bool EventQueue::pushLatest(const char* event, uint32_t at) {
  Lock lock(mutex_);
  bool room = m_.count < m_.CAPACITY;
  if (!room) dropFirst();
  append(event, at);
  return room;
}

bool EventQueue::take(PendingEvent& out) {
  Lock lock(mutex_);
  if (!m_.count) return false;
  out = m_.items[m_.first];
  dropFirst();
  return true;
}

bool EventQueue::oldest(PendingEvent& out, uint32_t& rank) {
  Lock lock(mutex_);
  if (!m_.count) return false;
  out = m_.items[m_.first];
  rank = m_.left;
  return true;
}

bool EventQueue::removeOldest(uint32_t rank) {
  Lock lock(mutex_);
  if (!m_.count || m_.left != rank) return false;
  dropFirst();
  return true;
}

uint32_t EventQueue::series() {
  Lock lock(mutex_);
  return m_.series;
}

bool EventQueue::peek(uint32_t index, PendingEvent& out) {
  Lock lock(mutex_);
  if (index >= m_.count) return false;
  out = m_.items[(m_.first + index) % m_.CAPACITY];
  return true;
}

void EventQueue::append(const char* event, uint32_t at) {
  PendingEvent& item = m_.items[(m_.first + m_.count) % m_.CAPACITY];
  memset(&item, 0, sizeof(item));
  strncpy(item.event, event, sizeof(item.event) - 1);
  item.at = at;
  m_.count++;
  m_.check = computeCheck();
}

void EventQueue::dropFirst() {
  m_.first = (m_.first + 1) % m_.CAPACITY;
  m_.count--;
  m_.left++;
  m_.check = computeCheck();
}

// FNV-1a, sur les événements et la place de la file : un contenu quelconque n'a pas la bonne somme
uint32_t EventQueue::computeCheck() const {
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&m_);
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(EventQueueMemory, check); i++) h = (h ^ bytes[i]) * 16777619u;
  return h;
}
