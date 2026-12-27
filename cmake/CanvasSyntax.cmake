set(WidgetNode [=[const auto n@index@ = tree.node("@type@", @parent@);
if (!n@index@) return false;
]=])
set(WidgetId [=[if (!tree.name(tree.at(@index@-1)->id(), @value@)) return false;
]=])
set(WidgetField [=[if (!tree.set(n@index@, "@type@", "@key@", @value@)) return false;
]=])
set(WidgetStyle [=[if (!tree.style(n@index@, "@screen_theme@", "@local_style@")) return false;
]=])
set(WidgetScopedStyle [=[Alpha::Engine::UI::WidgetTree::StyleContext s@index@{@style_parent@};
if (!tree.style(n@index@, "@screen_theme@", "@local_style@", @style_scope@, s@index@)) return false;
]=])
