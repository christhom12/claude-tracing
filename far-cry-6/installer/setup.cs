// FC6 RTGI setup: a self-extracting wrapper around the installer package.
// The package zip is an embedded resource ("package.zip"). Setup unpacks it to a temporary folder, runs
// Install.bat (or Uninstall.bat with /uninstall) in a console window, waits, then deletes the folder.
// Any arguments are passed on to install.ps1 (for example -GameDir "D:\Games\Far Cry 6", -CheckOnly).
// Built by installer\package.ps1 with the .NET Framework C# compiler that ships with Windows.
using System;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Text;

[assembly: AssemblyTitle("FC6 RTGI Setup")]
[assembly: AssemblyProduct("FC6 RTGI")]
[assembly: AssemblyDescription("Ray-traced GI and DLSS Ray Reconstruction for Far Cry 6 (ReShade add-on) - installer")]

static class Setup
{
	static int Main(string[] args)
	{
		Console.Title = "FC6 RTGI Setup";
		string dir = Path.Combine(Path.GetTempPath(), "FC6_RTGI_Setup_" + Guid.NewGuid().ToString("N").Substring(0, 8));
		try
		{
			Directory.CreateDirectory(dir);
			using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream("package.zip"))
			using (ZipArchive zip = new ZipArchive(s, ZipArchiveMode.Read))
			{
				foreach (ZipArchiveEntry e in zip.Entries)
				{
					string target = Path.GetFullPath(Path.Combine(dir, e.FullName));
					if (!target.StartsWith(dir, StringComparison.OrdinalIgnoreCase)) continue;
					if (string.IsNullOrEmpty(e.Name)) { Directory.CreateDirectory(target); continue; }
					Directory.CreateDirectory(Path.GetDirectoryName(target));
					e.ExtractToFile(target, true);
				}
			}

			bool uninstall = false;
			StringBuilder rest = new StringBuilder();
			foreach (string a in args)
			{
				if (a.Equals("/uninstall", StringComparison.OrdinalIgnoreCase) || a.Equals("-Uninstall", StringComparison.OrdinalIgnoreCase)) { uninstall = true; continue; }
				rest.Append(' ').Append(a.IndexOf(' ') >= 0 ? "\"" + a + "\"" : a);
			}
			string bat = Path.Combine(dir, uninstall ? "Uninstall.bat" : "Install.bat");
			ProcessStartInfo psi = new ProcessStartInfo(Environment.GetEnvironmentVariable("ComSpec") ?? "cmd.exe",
				"/c \"\"" + bat + "\"" + rest + "\"");
			psi.UseShellExecute = false;
			psi.WorkingDirectory = dir;
			using (Process p = Process.Start(psi))
			{
				p.WaitForExit();
				return p.ExitCode;
			}
		}
		catch (Exception ex)
		{
			Console.ForegroundColor = ConsoleColor.Red;
			Console.WriteLine("Setup failed: " + ex.Message);
			Console.ResetColor();
			Console.WriteLine("Press Enter to close.");
			Console.ReadLine();
			return 1;
		}
		finally
		{
			try { Directory.Delete(dir, true); } catch { }
		}
	}
}
