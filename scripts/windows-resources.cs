// Windows PowerShell 5.1 Add-Type requires C# 5 syntax; PowerShell 7 uses the same source.
using System;
using System.Collections;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace Pafpg.Build
{
    public static class WindowsResources
    {
        private const ushort English = 0x0409;
        private delegate bool NameCallback(IntPtr module, IntPtr type, IntPtr name, IntPtr parameter);
        private delegate bool LanguageCallback(IntPtr module, IntPtr type, IntPtr name, ushort language, IntPtr parameter);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr LoadLibraryExW(string path, IntPtr file, uint flags);
        [DllImport("kernel32.dll", SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool FreeLibrary(IntPtr module);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool EnumResourceNamesW(IntPtr module, IntPtr type, NameCallback callback, IntPtr parameter);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool EnumResourceLanguagesW(IntPtr module, IntPtr type, IntPtr name, LanguageCallback callback, IntPtr parameter);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr BeginUpdateResourceW(string path, [MarshalAs(UnmanagedType.Bool)] bool deleteExisting);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool UpdateResourceW(IntPtr update, IntPtr type, IntPtr name, ushort language, byte[] data, uint size);
        [DllImport("kernel32.dll", SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool EndUpdateResourceW(IntPtr update, [MarshalAs(UnmanagedType.Bool)] bool discard);

        private sealed class ResourceName
        {
            private readonly int id;
            private readonly string text;
            internal ResourceName(int value) { id = value; text = string.Empty; }
            internal ResourceName(IntPtr value)
            {
                if ((value.ToInt64() >> 16) == 0)
                {
                    id = value.ToInt32();
                    text = string.Empty;
                }
                else
                {
                    text = Marshal.PtrToStringUni(value);
                    if (text == null) { throw new InvalidDataException("Invalid resource name."); }
                }
            }
            internal IntPtr Allocate()
            {
                return text.Length == 0 ? new IntPtr(id) : Marshal.StringToHGlobalUni(text);
            }
            internal void Free(IntPtr pointer)
            {
                if (text.Length != 0) { Marshal.FreeHGlobal(pointer); }
            }
        }

        private static void CheckEnumeration(bool success)
        {
            if (success) { return; }
            var error = Marshal.GetLastWin32Error();
            if (error != 1812 && error != 1813 && error != 1814)
            {
                throw new Win32Exception(error, "Enumerating executable resources failed.");
            }
        }

        private static List<ushort> Languages(IntPtr module, int type, ResourceName name)
        {
            var languages = new List<ushort>();
            var pointer = name.Allocate();
            try
            {
                CheckEnumeration(EnumResourceLanguagesW(module, new IntPtr(type), pointer,
                    delegate(IntPtr m, IntPtr t, IntPtr n, ushort language, IntPtr p)
                    {
                        languages.Add(language);
                        return true;
                    }, IntPtr.Zero));
            }
            finally { name.Free(pointer); }
            if (languages.Count == 0) { languages.Add(English); }
            return languages;
        }

        private static void Put(IntPtr update, int type, ResourceName name, ushort language, byte[] data)
        {
            var pointer = name.Allocate();
            try
            {
                if (!UpdateResourceW(update, new IntPtr(type), pointer, language, data, (uint)data.Length))
                {
                    throw new Win32Exception(Marshal.GetLastWin32Error(), "Updating an executable resource failed.");
                }
            }
            finally { name.Free(pointer); }
        }

        private static void Align(BinaryWriter writer)
        {
            while (writer.BaseStream.Position % 4 != 0) { writer.Write((byte)0); }
        }

        private static byte[] Block(string key, ushort type, byte[] value, ushort valueLength, params byte[][] children)
        {
            using (var stream = new MemoryStream())
            using (var writer = new BinaryWriter(stream))
            {
                writer.Write((ushort)0);
                writer.Write(valueLength);
                writer.Write(type);
                writer.Write(Encoding.Unicode.GetBytes(key + "\0"));
                Align(writer);
                writer.Write(value);
                foreach (var child in children)
                {
                    Align(writer);
                    writer.Write(child);
                }
                var length = checked((ushort)stream.Length);
                stream.Position = 0;
                writer.Write(length);
                return stream.ToArray();
            }
        }

        private static byte[] VersionInfo(string version, int build, IDictionary strings)
        {
            var parsed = new Version(version);
            var patch = Math.Max(0, parsed.Build);
            if (parsed.Revision != -1 || parsed.Major > 65535 || parsed.Minor > 65535 || patch > 65535 ||
                build < 0 || build > 65535)
            {
                throw new ArgumentOutOfRangeException("version", "Version components must fit Windows version WORDs.");
            }
            var values = new SortedDictionary<string, string>(StringComparer.Ordinal);
            foreach (DictionaryEntry entry in strings)
            {
                var key = entry.Key as string;
                var value = entry.Value as string;
                if (string.IsNullOrEmpty(key) || value == null || key.IndexOf('\0') >= 0 || value.IndexOf('\0') >= 0)
                {
                    throw new ArgumentException("Version strings must have nonempty string keys and string values without NULs.");
                }
                values.Add(key, value);
            }
            var stringBlocks = new List<byte[]>();
            foreach (var pair in values)
            {
                stringBlocks.Add(Block(pair.Key, 1, Encoding.Unicode.GetBytes(pair.Value + "\0"),
                    checked((ushort)(pair.Value.Length + 1))));
            }
            byte[] fixedInfo;
            using (var stream = new MemoryStream())
            using (var writer = new BinaryWriter(stream))
            {
                var high = ((uint)parsed.Major << 16) | (uint)parsed.Minor;
                var low = ((uint)patch << 16) | (uint)build;
                foreach (var word in new uint[] { 0xFEEF04BD, 0x10000, high, low, high, low, 0x3F, 0, 0x40004, 1, 0, 0, 0 })
                {
                    writer.Write(word);
                }
                fixedInfo = stream.ToArray();
            }
            var table = Block("040904B0", 1, new byte[0], 0, stringBlocks.ToArray());
            var stringInfo = Block("StringFileInfo", 1, new byte[0], 0, table);
            var translation = Block("Translation", 0, new byte[] { 9, 4, 0xB0, 4 }, 4);
            var varInfo = Block("VarFileInfo", 1, new byte[0], 0, translation);
            return Block("VS_VERSION_INFO", 0, fixedInfo, 52, stringInfo, varInfo);
        }

        private static byte[] IconGroup(byte[] icon, List<byte[]> images)
        {
            if (icon.Length < 6 || BitConverter.ToUInt16(icon, 0) != 0 || BitConverter.ToUInt16(icon, 2) != 1)
            {
                throw new InvalidDataException("Expected a Windows ICO file.");
            }
            var count = BitConverter.ToUInt16(icon, 4);
            var directoryEnd = 6 + 16 * count;
            if (count == 0 || directoryEnd > icon.Length) { throw new InvalidDataException("Truncated ICO directory."); }
            using (var stream = new MemoryStream())
            using (var writer = new BinaryWriter(stream))
            {
                writer.Write((ushort)0);
                writer.Write((ushort)1);
                writer.Write(count);
                for (var index = 0; index < count; index++)
                {
                    var entry = 6 + 16 * index;
                    var length = BitConverter.ToUInt32(icon, entry + 8);
                    var offset = BitConverter.ToUInt32(icon, entry + 12);
                    if (length == 0 || offset < directoryEnd || (ulong)offset + length > (ulong)icon.Length)
                    {
                        throw new InvalidDataException("Invalid ICO image bounds.");
                    }
                    var image = new byte[checked((int)length)];
                    Buffer.BlockCopy(icon, checked((int)offset), image, 0, image.Length);
                    images.Add(image);
                    writer.Write(icon, entry, 12);
                    writer.Write(checked((ushort)(index + 1)));
                }
                return stream.ToArray();
            }
        }

        public static void Write(string executable, string iconPath, string version, int build, IDictionary strings)
        {
            var images = new List<byte[]>();
            var group = IconGroup(File.ReadAllBytes(iconPath), images);
            var versionInfo = VersionInfo(version, build, strings);
            var groups = new List<ResourceName>();
            var groupLanguages = new List<List<ushort>>();
            var versionName = new ResourceName(1);
            List<ushort> versionLanguages;
            var module = LoadLibraryExW(executable, IntPtr.Zero, 0x22);
            if (module == IntPtr.Zero) { throw new Win32Exception(Marshal.GetLastWin32Error(), "Opening executable resources failed."); }
            try
            {
                CheckEnumeration(EnumResourceNamesW(module, new IntPtr(14),
                    delegate(IntPtr m, IntPtr t, IntPtr n, IntPtr p)
                    {
                        groups.Add(new ResourceName(n));
                        return true;
                    }, IntPtr.Zero));
                if (groups.Count == 0) { groups.Add(new ResourceName(1)); }
                foreach (var name in groups) { groupLanguages.Add(Languages(module, 14, name)); }
                versionLanguages = Languages(module, 16, versionName);
            }
            finally
            {
                if (!FreeLibrary(module)) { throw new Win32Exception(Marshal.GetLastWin32Error(), "Closing executable resources failed."); }
            }
            var update = BeginUpdateResourceW(executable, false);
            if (update == IntPtr.Zero) { throw new Win32Exception(Marshal.GetLastWin32Error(), "Starting resource update failed."); }
            var commit = false;
            try
            {
                for (var index = 0; index < groups.Count; index++)
                {
                    foreach (var language in groupLanguages[index])
                    {
                        Put(update, 14, groups[index], language, group);
                        for (var imageIndex = 0; imageIndex < images.Count; imageIndex++)
                        {
                            Put(update, 3, new ResourceName(imageIndex + 1), language, images[imageIndex]);
                        }
                    }
                }
                foreach (var language in versionLanguages) { Put(update, 16, versionName, language, versionInfo); }
                commit = true;
            }
            finally
            {
                if (!EndUpdateResourceW(update, !commit))
                {
                    throw new Win32Exception(Marshal.GetLastWin32Error(), "Completing resource update failed.");
                }
            }
        }
    }
}
