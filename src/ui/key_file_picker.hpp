#pragma once
#include <functional>
#include <string>
namespace jianssh::ui {
struct KeyFilePickerResult { std::string path, error; };
// Optional platform override (used on Android/HarmonyOS to invoke SAF/DocumentViewPicker).
void set_key_file_picker_handler(std::function<KeyFilePickerResult()> handler);
// Blocking native dialog; invoke only on a worker thread. Empty fields mean cancellation.
KeyFilePickerResult choose_key_file();
}
