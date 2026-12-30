# XRGUI 布局速查

容器在测量时向子项询问所需大小，在排列时分配矩形。``cell`` 归父容器所有，保存这个子项在当前容器中的布局规则。以下代码使用 ``namespace gui = mo_yanxi::gui`` 和 ``namespace l = gui::layout``。

## 尺寸与约束

每个轴独立选择基准长度，再决定是否分配余量或承担缺口。

| 表达式 | 基准与分配 |
| --- | --- |
| ``l::fixed(48)`` | 48 个逻辑单位，随容器缩放 |
| ``l::content()`` | 询问子项的自然尺寸 |
| ``l::relative(.5f)`` | 取该轴可用长度的一半，父轴无界时回退到内容测量 |
| ``l::aspect(1.5f)`` | 本轴等于另一轴乘 1.5，避免两轴相互依赖 |
| ``l::fill(2)`` | 弹性容器中按权重 2 分配余量；单元素/交叉轴上下文占满可用空间 |
| ``l::content().grow().shrink(2)`` | 从内容尺寸开始，参与增长和压缩，压缩权重为 2 |
| ``l::fill().min(80).max(240)`` | 单元格级逻辑最小/最大限制（也可使用 ``.clamp(80, 240)``） |

分配器先扣除间距，按权重求解各项长度。某项达到最小或最大尺寸后，剩余空间交给仍能伸缩的项。所有项都到达下限后，剩余缺口作为溢出保留。百分比不按兄弟项权重归一化。

``l::constraints`` 是宽、高两个区间。``exact(n)`` 锁定长度，``at_most(n)`` 限制上界，``at_least(n)`` 限制下界，``range(lo, hi)`` 同时限制两端，默认 ``unbounded()``。例如 ``e.pre_acquire_size({l::exact(320), l::unbounded()})`` 可查询给定宽度时需要的高度。返回值为空表示控件未提供自然尺寸。

容器在 ``layout_elem()`` 中始终按照自身已被分配的 ``content_extent()`` 排列子项；``scroll_adaptor`` 自动向子项传递至少覆盖视口大小的 ``at_least`` 约束。``loose_group`` 的直接子项需要自行定位和调整大小（可调用 ``e.size_to_content()`` 按内容定尺寸），见 [完整示例](user_guide.md)。

## 横排、纵排与换行

```cpp
auto tools = page.emplace_back<gui::row>();
tools.cell().fit_content();
tools->set_gap(8);
tools->set_wrap(true);
tools->set_line_gap(6);
tools->set_align_items(l::item_align::center);
tools->set_justify(l::justify::space_between);
tools->set_last_justify(l::justify::start);
tools->emplace_back<gui::label>().cell().set_size(l::content().shrink());
tools->emplace_back<gui::slider1d>().cell().set_size(160).set_cross_size(l::fixed(28));
```

``row`` 和 ``column`` 的主轴分别是 X、Y。``set_size`` 控制主轴，``set_cross_size`` 控制交叉轴。``align_self`` 可覆盖单个子项的对齐方式。``set_gap`` 只作用于相邻项，``set_pad`` 补充相邻间距，``margin`` 从单元格内扣除，容器外沿留白用 ``set_self_border``。``flex_wrap`` 是开启换行的 ``row``，``set_end_line()`` 可指定断行。需要收纳多余按钮时使用 ``overflow_sequence``。

## 表单和网格

- ``form`` 在 ``table`` 上提供双列 ``add_row``。第一列按内容对齐，第二列占余宽。
- ``table`` 根据子项推导行列，``end_line()`` 开新行，``cell().span_line = true`` 将当前项延伸至行尾。``grid`` 使用显式轨道和单元格跨度。二者共享 ``track_layout``。
- ``uniform_grid`` 自动排布规则卡片。``set_min_item_width`` 根据空间决定列数，``set_columns`` 固定列数，``set_item_width`` 固定卡片宽度。高度可用 ``set_item_height`` 或宽高比 ``set_item_aspect_ratio`` 指定。
- 分离的多个容器可共用 ``l::size_group labels{l::direction::horizontal, l::range(72,128)}``。用 ``labels.add(label)`` 登记，分组对象须在共享期间存活。

```cpp
auto fields = page.emplace_back<gui::form>();
fields->set_gap({12, 8});
fields->add_row([](gui::label& title) { title.set_text("Name"); },
                [](gui::text_edit_prov& input) { input.set_hint_text(U"Name"); });
```

``set_visibility(gui::visibility::hidden)`` 隐藏且保留布局空间。``set_collapsed(true)`` 移除占位及相关间距，恢复时传入 ``false``。``create_back`` 和 ``emplace_back`` 会立即插入元素，后续追加子项后可通过句柄重新获取 ``cell()``。避免跨插入或删除操作保存单元格引用。

## 溢出与叠放

1. **重排**。给主轴有限的宽度，允许交叉轴增长。文本需要支持换行，列表可开启 ``set_wrap(true)``。
2. **裁剪与滚动**。组的 ``set_clip(true)`` 控制溢出裁剪。需要访问溢出的内容时，用 ``scroll_adaptor<T>`` 包装已有容器。``set_scroll_axis`` 选择 ``vertical``、``horizontal`` 或双轴 ``none``。滚动条占位后会重新测量内容。
3. **等比缩放**。``fit_box`` 接受一个子树。``set_design_size`` 指定设计大小，未设置时使用子项自然尺寸。``set_fit`` 选择 ``scale_down``、``contain``、``cover`` 或 ``none``，可附加锚点和最小缩放倍数。缩放同步作用于绘制和指针坐标，超出视口的部分裁剪。

```cpp
auto pane = page.emplace_back<gui::scroll_adaptor<gui::uniform_grid>>();
pane.cell().fill();
pane->set_scroll_axis(l::direction::vertical);
auto& cards = pane->get_item();
cards.set_min_item_width(215);
cards.set_item_height(46);
cards.set_gap({8, 0});

auto hud = stack.emplace_back<gui::fit_box>();
hud.cell().anchor(gui::align::pos::top_right)
          .width(l::relative(.4f)).height(l::fixed(180)).inset(8);
hud->set_design_size(mo_yanxi::math::vec2{480, 180});
hud->set_fit(l::fit_mode::scale_down, gui::align::pos::top_right);
hud->emplace<gui::row>(0);
```

``stack`` 是 ``scaling_stack``。锚点决定放置位置，宽高规则决定分配区域，``inset`` 在区域内留白。固定头部与可伸展正文也可直接使用 ``head_body``，可拖动的分隔区使用 ``split_pane``。
