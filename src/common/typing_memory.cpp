#include "typing_memory.h"
#if defined(_WIN32) && !defined(OC_PROFILE_ONLY)
#include "background_writer.h"
#include "process_security.h"
#include <windows.h>
#include <wincrypt.h>
#include <atomic>
#include <type_traits>
#endif
#include "../prediction/casing.h"
#include <algorithm>
#include <cwctype>

namespace TypingMemory
{
    constexpr std::wstring_view kMarks = L".,!?;:";
    bool IsMark(std::wstring_view text)
    {
        return text.size() == 1 && kMarks.find(text[0]) != kMarks.npos;
    }

    std::wstring_view LastWord(std::wstring_view before)
    {
        if (!before.ends_with(L' ')) return {};
        before.remove_suffix(1);
        auto boundary = before.find_last_of(L" \r\n\t");
        return before.substr(boundary == before.npos ? 0 : boundary + 1);
    }

    uint64_t Key(Kind kind, std::wstring_view word, std::wstring_view candidate)
    {
        auto simple = [](std::wstring_view text)
        {
            return !text.empty() && text.size() <= 32 &&
                std::all_of(text.begin(), text.end(), [](wchar_t c) { return std::iswalpha(c) != 0; });
        };
        // Only a reversible correction may contain a short phrase. Keep digits,
        // paths and account identifiers out of preference keys.
        auto phrase = [](std::wstring_view text) {
            return !text.empty() && text.size()<=48 && std::all_of(text.begin(),text.end(),[](auto c){
                auto base=Casing::Base(Casing::Lower(c));
                return (base>=L'a' && base<=L'z') || c==L' ' || c==L'\'' || c==0x2019 || c==L',';
            });
        };
        if (word.size() < 2 || (kind==Kind::Undo ? (!phrase(word) || !phrase(candidate)) :
            (!simple(word) || !(kind == Kind::Mark ? IsMark(candidate) : simple(candidate)))))
            return 0;
        uint64_t h = 14695981039346656037ULL ^ static_cast<uint64_t>(kind);
        for (auto part : {word, candidate})
        {
            for (auto c : part) h = (h ^ Casing::Lower(c)) * 1099511628211ULL;
            h *= 1099511628211ULL;
        }
        return h & ~15ULL;
    }

    unsigned Profile::Count(uint64_t key) const
    {
        if (key)
            for (auto v : entries)
                if ((v & ~15ULL) == key) return static_cast<unsigned>(v & 15);
        return 0;
    }

    void Profile::Add(uint64_t key)
    {
        if (!key) return;
        auto found = std::find_if(entries.begin(), entries.end(), [key](uint64_t v) { return (v & ~15ULL) == key; });
        unsigned count = 1;
        if (found == entries.end()) found = entries.begin();
        else count = (std::min)(15u, static_cast<unsigned>(*found & 15) + 1);
        std::move(found + 1, entries.end(), found);
        entries.back() = key | count;
    }

    void Profile::Protect(Suggestions &s) const
    {
        if (s.phrase && !s.middleIsActive && Count(Key(Kind::Undo,s.word,s.middle)) >= 1)
        {
            s.middle.clear();
            s.why = L"previously reverted";
        }
        if (s.middleIsActive && Count(Key(Kind::Undo, s.word, s.middle)) >= 1)
        {
            s.middleIsActive = false;
            s.learnIfKept = false;
            s.why = L"previously reverted";
        }
    }

    void Profile::Rank(std::wstring_view before, std::vector<std::wstring> &choices) const
    {
        if (choices.size() != 3 || !entries.back()) return;
        auto word = LastWord(before);
        if (word.size() < 2) return;
        size_t best = 0;
        unsigned score = 1;
        for (size_t i = 0; i < choices.size(); ++i)
        {
            unsigned n = Count(Key(Kind::Choice, word, choices[i]));
            if (n > score) { best = i; score = n; }
        }
        std::rotate(choices.begin(), choices.begin() + best, choices.begin() + best + 1);
        // Punctuation is click-only. Never displace the central suggestion.
        score = 2;
        for (auto mark : kMarks)
        {
            unsigned n = Count(Key(Kind::Mark, word, std::wstring_view(&mark, 1)));
            if (n > score) { choices.back().assign(1, mark); score = n; }
        }
    }

#if defined(_WIN32) && !defined(OC_PROFILE_ONLY)
    // Preserve the original preferences layout. A generation change invalidates writes
    // queued before the user disabled or cleared personalization.
    struct Stored
    {
        DWORD version = 1;
        DWORD epoch = 0; // odd = enabled
        Profile profile;
    };

    static Stored Read(const wchar_t *path)
    {
        Stored data{};
        DWORD bytes = sizeof(data);
        if (RegGetValueW(HKEY_CURRENT_USER, path, L"Preferences", RRF_RT_REG_BINARY, nullptr, &data, &bytes)
            != ERROR_SUCCESS || bytes != sizeof(data) || data.version != 1) return {};
        return data;
    }

    static bool OptedIn(const wchar_t *path)
    {
        DWORD value = 0, bytes = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, path, L"LearnSequences", RRF_RT_REG_DWORD,
            nullptr, &value, &bytes) == ERROR_SUCCESS && value == 1;
    }

    static bool Change(const wchar_t *path, DWORD expected, uint64_t key, bool enabled, bool reset,
                       int sequences = -1)
    {
        if (!ProcessSecurity::MayWriteUserFiles()) return false;
        HANDLE lock = ProcessSecurity::OpenLockMutex(L"Local\\OpenCorrectPreferencesV1");
        if (!lock) return false;
        DWORD wait = WaitForSingleObject(lock, 200);
        bool ok = false;
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED)
        {
            auto data = Read(path);
            if (!key || ((expected & 1) && data.epoch == expected))
            {
                if (key) data.profile.Add(key);
                else
                {
                    if (sequences >= 0) enabled = (data.epoch & 1) != 0;
                    data.epoch = ((data.epoch + 2u) & ~1u) | (enabled ? 1u : 0u);
                    if (reset) data.profile = {};
                }
                ok = RegSetKeyValueW(HKEY_CURRENT_USER, path, L"Preferences", REG_BINARY, &data, sizeof(data)) == ERROR_SUCCESS;
                if (ok && sequences >= 0)
                    ok = RegSetKeyValueW(HKEY_CURRENT_USER, path, L"LearnSequences", REG_DWORD,
                        &sequences, sizeof(sequences)) == ERROR_SUCCESS;
                if (ok && reset)
                {
                    auto status = RegDeleteKeyValueW(HKEY_CURRENT_USER, path, L"PersonalV1");
                    ok = status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
                }
            }
            ReleaseMutex(lock);
        }
        CloseHandle(lock);
        return ok;
    }

#ifdef OC_MEMORY_TEST
    bool TestStorage()
    {
        const auto path = std::wstring(L"Software\\OpenCorrectTest-") + std::to_wstring(GetCurrentProcessId());
        HKEY key = nullptr;
        DWORD disposition = 0;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_WRITE, nullptr,
            &key, &disposition) != ERROR_SUCCESS) return false;
        RegCloseKey(key);
        if (disposition != REG_CREATED_NEW_KEY) return false;
        auto id = Key(Kind::Choice, L"buona", L"serata");
        auto p = path.c_str();
        bool ok = !Read(p).epoch && Change(p, 0, 0, true, false);
        auto epoch = Read(p).epoch;
        ok = ok && Change(p, epoch, id, true, false) && Read(p).profile.Count(id) == 1 &&
            Change(p, 0, 0, false, false) && !Change(p, epoch, id, true, false) &&
            Change(p, 0, 0, true, false) && Read(p).profile.Count(id) == 1 &&
            Change(p, 0, 0, true, true) && !Change(p, epoch, id, true, false) && !Read(p).profile.Count(id);
        return RegDeleteKeyW(HKEY_CURRENT_USER, p) == ERROR_SUCCESS && ok;
    }
#endif

    bool Enabled() { return (Read(kPath).epoch & 1) != 0; }
    bool Configure(bool enabled, bool reset) { return Change(kPath, 0, 0, enabled, reset); }

    bool SequencesEnabled() { return OptedIn(kPath); }
    bool SetSequencesEnabled(bool enabled) { return Change(kPath, 0, 0, false, false, enabled); }

    static unsigned Today()
    {
        FILETIME time;
        GetSystemTimeAsFileTime(&time);
        return static_cast<unsigned>(((uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime) / 864000000000ULL);
    }

    // Only the worker opens the encrypted profile. Never fall back to plaintext
    // or replace a profile which is unreadable or has a different format.
    static_assert(std::is_trivially_copyable_v<Personal::Model>);
    static bool Load(const wchar_t *path, Personal::Model &model)
    {
        std::array<BYTE, sizeof(model)+4096> buffer;
        DWORD bytes = sizeof(buffer);
        auto result = RegGetValueW(HKEY_CURRENT_USER, path, L"PersonalV1", RRF_RT_REG_BINARY,
            nullptr, buffer.data(), &bytes);
        if (result == ERROR_FILE_NOT_FOUND) return true;
        if (result != ERROR_SUCCESS || !bytes) return false;
        DATA_BLOB input{bytes, buffer.data()}, plain{};
        if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain))
            return false;
        bool ok = plain.cbData == sizeof(model);
        if (ok) memcpy(&model, plain.pbData, sizeof(model));
        SecureZeroMemory(plain.pbData, plain.cbData);
        LocalFree(plain.pbData);
        return ok && model.Valid();
    }

    static bool Save(const wchar_t *path, Personal::Model &model)
    {
        DATA_BLOB input{sizeof(model), reinterpret_cast<BYTE *>(&model)}, cipher{};
        if (!CryptProtectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &cipher))
            return false;
        auto status = RegSetKeyValueW(HKEY_CURRENT_USER, path, L"PersonalV1", REG_BINARY,
            cipher.pbData, cipher.cbData);
        LocalFree(cipher.pbData);
        return status == ERROR_SUCCESS;
    }

    // Cross-process read/merge/write uses the same lock as reset and opt-out.
    static std::shared_ptr<const Personal::Model> Sync(const wchar_t *path, DWORD epoch, Personal::Sample sample)
    {
        if (!(epoch & 1) || !ProcessSecurity::MayWriteUserFiles()) return {};
        auto model = std::make_shared<Personal::Model>();
        HANDLE lock = ProcessSecurity::OpenLockMutex(L"Local\\OpenCorrectPreferencesV1");
        if (!lock) return {};
        auto wait = WaitForSingleObject(lock, 200);
        bool ok = false;
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED)
        {
            ok = epoch == Read(path).epoch && OptedIn(path) && Load(path, *model);
            if (ok && sample.fingerprint)
            {
                model->Add(sample, Today());
                ok = Save(path, *model);
            }
            ReleaseMutex(lock);
        }
        CloseHandle(lock);
        return ok ? model : nullptr;
    }

    struct Cache
    {
        std::atomic<std::shared_ptr<const Personal::Model>> current;
    };

    static void Schedule(std::shared_ptr<Cache> cache, DWORD epoch, Personal::Sample sample)
    {
        // BackgroundWriter has a synchronous fallback on thread-pool failure.
        // Skip optional model I/O in that case, and bound outstanding work.
        if (cache.use_count() > 16) return;
        BackgroundWriter::Queue([cache, epoch, sample, caller = GetCurrentThreadId()] {
            if (caller != GetCurrentThreadId())
                cache->current.store(Sync(kPath, epoch, sample));
        });
    }

    void Session::Confirm(bool nextLetter)
    {
        auto sample = sequence.Confirm(nextLetter);
        if (_cache && sample.fingerprint) Schedule(_cache, _epoch, sample);
    }

    void Session::Predict(const SuggestionEngine &engine, std::wstring_view before,
                          std::vector<std::wstring> &choices) const
    {
        if (_cache)
            if (auto model = _cache->current.load()) model->Rank(engine, before, choices, Today());
    }

    void Session::Personalize(const SuggestionEngine &engine, std::wstring_view before, Suggestions &s) const
    {
        if (_cache)
            if (auto model = _cache->current.load()) model->Complete(engine, before, s, Today());
    }

#ifdef OC_MEMORY_TEST
    bool TestPersonalStorage(const SuggestionEngine &engine)
    {
        const auto path = std::wstring(L"Software\\OpenCorrectPersonalTest-") + std::to_wstring(GetCurrentProcessId());
        const auto p = path.c_str();
        HKEY key = nullptr;
        DWORD disposition = 0;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, p, 0, nullptr, REG_OPTION_VOLATILE, KEY_WRITE, nullptr,
            &key, &disposition) != ERROR_SUCCESS) return false;
        RegCloseKey(key);
        if (disposition != REG_CREATED_NEW_KEY) return false;
        Personal::Stream stream;
        stream.Boundary(5, L' ');
        stream.Finish(engine, L"Buona ", L"Buona");
        stream.Confirm();
        stream.Boundary(8, L' ');
        stream.Finish(engine, L"Buona riunione ", L"riunione");
        auto sample = stream.Confirm();
        bool ok = Change(p, 0, 0, true, false) && !Sync(p, Read(p).epoch, sample) &&
            Change(p, 0, 0, true, false, 1);
        auto epoch = Read(p).epoch;
        for (int i = 0; i < 3; ++i) ok = ok && Sync(p, epoch, sample);
        auto saved = Sync(p, epoch, {});
        std::vector<std::wstring> choices;
        if (saved) saved->Rank(engine, L"Buona ", choices, Today());
        ok = ok && choices.size() == 3 && choices.front() == L"riunione" &&
            Change(p, 0, 0, true, false, 0) && !Sync(p, epoch, sample) &&
            Change(p, 0, 0, true, false, 1) && !Sync(p, epoch, sample);
        epoch = Read(p).epoch;
        DWORD bad = 1;
        ok = ok && RegSetKeyValueW(HKEY_CURRENT_USER, p, L"PersonalV1", REG_BINARY, &bad, sizeof(bad)) == ERROR_SUCCESS &&
            !Sync(p, epoch, sample) && Change(p, 0, 0, true, true) && !Sync(p, epoch, sample);
        auto cleared = Sync(p, Read(p).epoch, {});
        return RegDeleteKeyW(HKEY_CURRENT_USER, p) == ERROR_SUCCESS && ok && cleared && !cleared->Size();
    }
#endif

    void Session::Refresh()
    {
        auto now = GetTickCount64();
        if (now < _refreshAfter) return;
        _refreshAfter = now + 1000;
        auto data = ProcessSecurity::MayWriteUserFiles() ? Read(kPath) : Stored{};
        bool active = (data.epoch & 1) && OptedIn(kPath);
        if (!active || _epoch != data.epoch)
        {
            sequence = {};
            _cache.reset();
            _nextSync = 0;
        }
        if (active && now >= _nextSync)
        {
            if (!_cache) _cache = std::make_shared<Cache>();
            Schedule(_cache, data.epoch, {});
            _nextSync = now + 5000;
        }
        _epoch = data.epoch;
        _profile = (_epoch & 1) ? data.profile : Profile{};
    }

    void Session::Record(uint64_t key)
    {
        if (!key || !(_epoch & 1)) return;
        _profile.Add(key);
        BackgroundWriter::Queue([epoch = _epoch, key]() { Change(kPath, epoch, key, false, false); });
    }
#endif
}
