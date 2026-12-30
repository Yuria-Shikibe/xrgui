# XRGUI 样式树

样式表达式按值保存绘制函数和子节点。控件共享样式时，用 `style::make_style` 把表达式转换成 `style::style_handle<T>`。下面的例子使用 `mo_yanxi::gui` 命名空间，需要导入 `mo_yanxi.gui.infrastructure`、`mo_yanxi.gui.style.tree.bounds` 和 `mo_yanxi.gui.style.elem_style_draw_primitives`。

```cpp
auto make_panel(style::palette base, style::palette focus) {
    using namespace style;
    return make_style(style::sequence(
        layer<1>(draw(primitives::draw_filled_rect{base})),
        layer<1>(when(state::focused && !state::disabled,
            side_strip<bounds::side_dir::left>(3.f,
                draw(primitives::draw_filled_rect{focus})))),
        metrics(default_border)));
}
```

`layer<1>` 对应第 0 层，`layer<2>` 对应第 1 层，掩码 0 表示所有层。上述面板无论是否获得焦点都为侧边条预留 3 像素，避免文字跳动。

## 注册、快照和绑定

在场景线程修改注册表。已有默认样式时，通过切片添加命名样式。再次调用 `register_style<T>` 会重置该类型的整个集合。切片及其代理借用注册表，在删除集合、清空或移动注册表后须重新获取。

```cpp
auto slice = panel.get_style_tree_manager().get_slice<elem>().value();
slice["panel"] = make_panel(base, focus);
slice["panel"][style::family_variant::accent] = make_panel(accent, focus);

panel.bind_style("panel", style::family_variant::accent);
slice["panel"][style::family_variant::accent] = make_panel(new_accent, focus);
```

- 绑定立即解析一次，后续替换在下一次 `scene::layout()` 前生效。先更新主题和注册表，再布局、绘制。
- `unbind_style()` 保留当前快照。`set_style(handle)` 和 `set_style(variant)` 解除绑定并设置快照。`set_style()` 解除绑定并清空外观。
- 滑块和进度条的内容样式独立使用 `bind_content_style` 和 `unbind_content_style`。背景度量参与控件布局，内容绘制使用已计算的内容区。
- `find<T>` 和 `require<T>` 精确查找指定项，缺失时分别返回空句柄或抛出异常。`resolve<T>` 依次查找命名变体、命名默认项、类型默认族的对应变体、类型默认项。空名称指向类型默认族。

## 度量与主题

`metrics(spacing)` 提供基本间距，`inset(spacing)` 提供附加间距。`sequence` 按边取最大的基本间距，再累加附加间距。`overlay` 按边取各分支总间距的最大值。`side_strip` 已包含附加间距，无需再加同宽的 `inset`。只修改绘制范围可用 `transform`。

```cpp
style::theme_slot<border_t> padding{default_border};
auto expression = style::sequence(
    style::layer<1>(style::draw(style::primitives::draw_filled_rect{base})),
    style::metrics(padding.ref()));
panel.set_style(style::make_style(std::move(expression)));
padding.set(border_t{12, 12, 8, 8});
```

快照固定的是样式对象。其内部的 `theme_ref` 和 React Flow 输入仍会更新。主题槽值在场景线程、两帧之间写入。动态度量在布局前查询，只有间距改变才传播布局失效。自定义 `metrics<elem>(fn)` 应无副作用且不抛异常，避免依赖自身本轮布局结果。

## 执行边界

普通静态组合在共享根节点录成一次回调。需要展开录制可使用 `recorded(child)`，强制直接执行可用 `direct(child)`。自定义节点应声明 `target_type`，提供 `execute`、`record` 或 `query`。具有独立录制行为的节点默认保留其录制路径。

录制器借用对象地址。不要在回放期间改变容器结构、销毁回调宿主或修改主题。通过控件的样式设置接口替换样式，场景会安排相应通道重新录制。表达式中捕获的引用和借用区间须覆盖整个样式使用期。
