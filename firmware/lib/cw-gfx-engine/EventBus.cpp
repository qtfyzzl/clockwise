
#include "EventBus.h"

void EventBus::broadcast(EventType event, Sprite* sender) {
  for (uint8_t i = 0; i < _subNum; i++) {
    _subscriptions[i]->execute(event, sender);
  }
}


void EventBus::subscribe(EventTask* task) {
  for (uint8_t i = 0; i < _subNum; i++) {
    if (_subscriptions[i] == task) {
      return;
    }
  }
  if (_subNum < 5) {
    _subscriptions[_subNum] = task;
    _subNum++;
  } else {
    Serial.println("Out of space");
  }
}

void EventBus::clear() {
  _subNum = 0;
}
