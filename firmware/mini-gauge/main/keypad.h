#pragma once
void keypad_open(const char *title, const char *initial, void (*done)(const char *text));
void keypad_close(void);
