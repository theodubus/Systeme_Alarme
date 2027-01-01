#pragma once
// Mémoire RTC : une section à part, que le banc remplit de n'importe quoi au départ, comme une mise sous tension, et
// garde d'un setup() à l'autre, comme un redémarrage sans coupure
#define RTC_NOINIT_ATTR __attribute__((section("rtc_noinit")))
extern char __start_rtc_noinit[], __stop_rtc_noinit[];  // posés par l'éditeur de liens
