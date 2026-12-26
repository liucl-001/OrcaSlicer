# 许可范围

这个仓库里有三部分代码，许可各不相同。**判断依据是文件路径，不是根目录的 LICENSE。**

| 路径 | 许可 | 说明 |
| --- | --- | --- |
| 其余全部（`src/`、`deps/`、`resources/` 等，`src/slic3rw` 除外） | AGPL-3.0 | 上游 OrcaSlicer 的代码与本文档作者对它的修改，见根 `LICENSE` |
| `src/slic3rw/slicer/**` | AGPL-3.0 | 切片服务：本仓唯一链接 `libslic3r` 与 wx 的自研程序，边界即在此目录 |
| `src/slic3rw/**`（其余） | Mulan PSL v2 | 本文档作者自研的壳、传输、插件宿主，全文见 `src/slic3rw/LICENSE` |

## 规则

1. 上游文件保持 AGPL-3.0 原样，包括版权头；对上游文件的修改同样是 AGPL-3.0。
2. `src/slic3rw/**` 的代码是独立实现，不复制上游实现、不 include 上游头文件、不链接 `libslic3r`。
3. **`src/slic3rw` 的目标不得链入 AGPL 可执行文件。** 一旦被链进 OrcaSlicer 那个 GUI exe，这部分代码
   事实上就随 AGPL 分发，切分也就白做了。CMake 里对此有注释约束。
4. 反方向同样成立：AGPL 那一侧不 include `src/slic3rw` 的头（`src/slic3rw/slicer` 除外，它本身就是 AGPL），
   两侧只经 HTTP 与 3MF/STL/G-code 文件交换数据。
5. 发行时三个程序放在同一个安装包里属于“聚合”，各自按各自许可走。
6. 如果哪天要把 `src/slic3rw` 的代码并入上游（反向），Mulan PSL v2 与 AGPL-3.0 不冲突，但要在那次
   合并里显式改成 AGPL-3.0。

## 为什么不是全仓库一个许可

切片核心是 AGPL，必须保持；而壳、插件宿主和闭源业务插件要能各自私有化。两者只能靠进程边界分开：
同一个可执行文件里只能有一个许可。分工与执行顺序见 `src/slic3rw/docs/repo-split.md`。

以上是工程约束，不构成法律意见。
