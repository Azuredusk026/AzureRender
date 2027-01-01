#pragma once
namespace azurerender::ui {
// The editor persists the first two values in editor.language (0..1).
// Chinese remains available to legacy callers and searches of source labels.
enum class Language { English = 0, TraditionalChinese = 1, Chinese = 2 };
void setLanguage(Language language);
Language language();
// UI-thread only. Returned catalog text remains valid across language changes.
// Unknown text is returned untouched; callers must not pass transient pointers.
const char* tr(const char* text);
// Look up an alternate language for searches without changing the current UI.
const char* translate(const char* text, Language target);
}
