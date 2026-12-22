package com.virtualapplications.play.database;

import android.os.Environment;

import org.apache.commons.lang3.StringUtils;
import org.apache.commons.io.IOUtils;

import java.io.InputStream;
import java.util.HashSet;

import static com.virtualapplications.play.BootablesInterop.updateLibrary;

public class GameIndexer
{
	private static HashSet<String> getExternalMounts()
	{
		final HashSet<String> out = new HashSet<>();
		String reg = "(?i).*(//|vold).*(vfat|ntfs|exfat|fat32|ext3|ext4|fuse|sdfat|cifs).*rw.*";
		try
		{
			final Process process = new ProcessBuilder().command("mount")
					.redirectErrorStream(true).start();
			InputStream is = process.getInputStream();
			byte[] contents = IOUtils.toByteArray(is);
			is.close();
			process.waitFor();

			String s = new String(contents);
			String[] lines = s.split("\n");
			for (String line : lines)
			{
				if (StringUtils.containsIgnoreCase(line, "secure"))
					continue;
				if (StringUtils.containsIgnoreCase(line, "asec"))
					continue;
				if ((StringUtils.containsIgnoreCase(line, "/mnt/runtime")
						|| StringUtils.containsIgnoreCase(line, "/mnt/remote")) && StringUtils.containsIgnoreCase(line, "cifs"))
					continue;

				if (line.matches(reg))
				{
					String[] parts = line.split(" ");
					for (String part : parts)
					{
						if (part.startsWith("/"))
							if (!StringUtils.containsIgnoreCase(part, "vold") && !StringUtils.containsIgnoreCase(part, "//"))
								out.add(part);
					}
				}
			}
		}
		catch (final Exception e)
		{
			// SDCard Exception
		}
		return out;
	}

	private static HashSet<String> getScanDirectories()
	{
		HashSet<String> extStorage = getExternalMounts();
		extStorage.add(Environment.getExternalStorageDirectory().getAbsolutePath());
		HashSet<String> result = new HashSet<>();
		for(String anExtStorage : extStorage)
		{
			String sdCardPath = anExtStorage.replace("mnt/media_rw", "storage");
			result.add(sdCardPath);
		}
		return result;
	}

	public static void update(boolean fullScan)
	{
		updateLibrary(getScanDirectories().toArray(new String[0]), fullScan);
	}
}
