// MdImageCache.h - 图片加载与缓存
//
// 职责边界：**本文件不含任何网络代码**。网络图由宿主负责，本类只接受"已经拿到的
// 图像对象"。加载顺序：
//   1. 宿主注入（set）——异步下载完成后由宿主放进来；
//   2. 宿主的 loader 回调；
//   3. 本地文件（相对 base_dir，按扩展名选 FLTK 解码器）。
//
// 所有权约定：
//   * set() 传入的、loader() 返回的图归**宿主**，本类不 delete；
//   * 本地文件读进来的图归**本类**，clear()/析构时释放；
//   * 缩放副本一律归本类。

#ifndef PMD_MD_IMAGE_CACHE_H
#define PMD_MD_IMAGE_CACHE_H

#include <functional>
#include <map>
#include <string>

class Fl_Image;

namespace pmd {

class MdImageCache {
 public:
  /// 自定义来源。返回 nullptr 表示"我这儿没有"，调用方会继续试本地文件。
  /// 返回的图归宿主所有。
  using Loader = std::function<Fl_Image *(const std::string &src)>;

  MdImageCache();
  ~MdImageCache();

  MdImageCache(const MdImageCache &) = delete;
  MdImageCache &operator=(const MdImageCache &) = delete;

  // --- 配置（改完需要重新排版）
  void loader(Loader fn) { loader_ = std::move(fn); }
  /// 相对路径的基准目录，结尾的分隔符会被去掉。
  void base_dir(const std::string &dir);
  const std::string &base_dir() const { return base_dir_; }

  // --- 内容
  /// 丢掉全部缓存（含缩放副本）。已注入的图不会被 delete。
  void clear();

  /// 宿主注入一张图（不转移所有权）。传 nullptr 表示"确定取不到"，
  /// 之后不会再重试加载 —— 这样占位框不会每帧重试。
  void set(const std::string &src, Fl_Image *img);

  /// 查询尺寸，必要时触发加载。
  bool size(const std::string &src, int *w, int *h);

  /// 原始图（未缩放）。拿不到返回 nullptr。
  Fl_Image *get(const std::string &src);

  /// 按目标尺寸取绘制用图：尺寸相同返回原图，否则返回缓存的缩放副本。
  /// 返回 nullptr 表示取不到图，调用方应画占位框。
  Fl_Image *render(const std::string &src, int w, int h);

  /// 加载失败时回调。**可能在排版过程中同步触发**，里面不要直接重排，
  /// 把工作丢到事件循环（Fl::awake / 超时回调）再调 MdView::set_image()。
  std::function<void(const std::string &src)> on_missing;

 private:
  struct Entry {
    Fl_Image *img = nullptr;  ///< 原图
    int w = 0;
    int h = 0;
    bool owned = false;   ///< 本类自己读进来的，销毁时要 delete
    bool tried = false;   ///< 已经尝试过加载（失败也不再重试）
    Fl_Image *scaled = nullptr;  ///< 缩放副本，避免每帧重采样
    int scaled_w = 0;
    int scaled_h = 0;
  };

  /// 已缓存则返回，否则加载并缓存。失败也缓存（img == nullptr）。
  Entry *fetch(const std::string &src);

  std::map<std::string, Entry> entries_;
  Loader loader_;
  std::string base_dir_;
};

}  // namespace pmd

#endif  // PMD_MD_IMAGE_CACHE_H
