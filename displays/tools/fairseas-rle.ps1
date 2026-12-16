# Decoder for the FairSeas display's compressed screen format (/screen?z=1), shared by get-screen.ps1 and
# screen-mirror.ps1 (dot-source it). Format: "FSZ1", width u16, height u16, then runs of (count u16, RGB565 u16),
# little-endian, rows top to bottom. [FairSeasRle]::Decode(bytes) returns a System.Drawing.Bitmap.
Add-Type -AssemblyName System.Drawing
if (-not ("FairSeasRle" -as [type])) {
  Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System; using System.Drawing; using System.Drawing.Imaging; using System.Runtime.InteropServices;
public static class FairSeasRle {
  public static Bitmap Decode(byte[] d) {
    if (d.Length < 8 || d[0] != 'F' || d[1] != 'S' || d[2] != 'Z' || d[3] != '1') throw new Exception("not an FSZ1 frame");
    int w = d[4] | d[5] << 8, h = d[6] | d[7] << 8, n = w * h;
    var px = new int[n]; int p = 0;
    for (int i = 8; i + 3 < d.Length && p < n; i += 4) {
      int cnt = d[i] | d[i + 1] << 8, v = d[i + 2] | d[i + 3] << 8;
      int r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
      int argb = unchecked((int)0xFF000000) | ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
      for (int k = 0; k < cnt && p < n; k++) px[p++] = argb;
    }
    var bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb);
    var bd = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
    for (int y = 0; y < h; y++) Marshal.Copy(px, y * w, bd.Scan0 + y * bd.Stride, w);
    bmp.UnlockBits(bd); return bmp;
  }
}
'@
}
