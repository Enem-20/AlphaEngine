set(WidgetNode [=[const auto n@index@ = tree.node("@type@", @parent@);
if (!n@index@) return false;
]=])
set(WidgetId [=[if (id == @value@) return tree.at(@index@-1);
]=])
set(WidgetField [=[if (!tree.set(n@index@, "@type@", "@key@", @value@)) return false;
]=])
