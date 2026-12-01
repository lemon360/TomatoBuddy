using System.Windows.Media.Imaging;
namespace TomatoBuddy;
internal static class BitmapAssets
{
 public static BitmapImage Load(string name, int width)
 {
  var bitmap = new BitmapImage(); bitmap.BeginInit();
  bitmap.UriSource = new Uri("pack://application:,,,/Assets/" + name);
  bitmap.DecodePixelWidth = width; bitmap.CacheOption = BitmapCacheOption.OnLoad;
  bitmap.EndInit(); bitmap.Freeze(); return bitmap;
 }
}
