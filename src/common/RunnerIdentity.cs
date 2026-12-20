using System;
using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;

internal static class RunnerIdentity {
    // Official VODKA v0.5.2 (9ce1d88) does not supply an OriginalFilename resource.
    const long Vodka052Bytes = 26645504;
    const string Vodka052Sha256 = "07EE3CDCC213AD32D77B9B8420ECD9F68546C7C1F04203A9DCAE4535E5A96912";

    static bool KnownName(string name) {
        return Array.Exists(new[]{"larp.exe","vodka.exe","tequila.exe","game_scarlett_master.exe"},
            known => String.Equals(name, known, StringComparison.OrdinalIgnoreCase));
    }

    internal static bool IsRunner(string executable) {
        if (KnownName(Path.GetFileName(executable))) return true;
        try {
            var version = FileVersionInfo.GetVersionInfo(executable);
            if (KnownName(version.OriginalFilename)) return true;
            var file = new FileInfo(executable);
            if (!file.Exists || file.Length != Vodka052Bytes) return false;
            using (var data = file.OpenRead())
            using (var sha = SHA256.Create())
                return String.Equals(BitConverter.ToString(sha.ComputeHash(data)).Replace("-", ""),
                    Vodka052Sha256, StringComparison.OrdinalIgnoreCase);
        } catch (IOException) { return false; }
          catch (UnauthorizedAccessException) { return false; }
    }

    internal static bool HasRunner(string directory) {
        if (File.Exists(Path.Combine(directory, "larp.exe"))) return true;
        if (!Directory.Exists(directory)) return false;
        try {
            foreach (string executable in Directory.EnumerateFiles(directory, "*.exe"))
                if (IsRunner(executable)) return true;
        } catch (IOException) {}
          catch (UnauthorizedAccessException) {}
        return false;
    }
}
