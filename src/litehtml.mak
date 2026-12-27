# Source lists from litehtml v0.10 and its bundled Gumbo CMakeLists.txt.
LITEHTML_HEADERS = $(LITEHTML)\include\litehtml.h $(LITEHTML)\include\litehtml\*.h
GUMBO_HEADERS = $(GUMBO)\include\gumbo.h $(GUMBO)\include\gumbo\*.h

LITEHTML_OBJECTS = \
    $(OBJDIR)\litehtml\codepoint.obj \
    $(OBJDIR)\litehtml\css_length.obj \
    $(OBJDIR)\litehtml\css_selector.obj \
    $(OBJDIR)\litehtml\css_tokenizer.obj \
    $(OBJDIR)\litehtml\css_parser.obj \
    $(OBJDIR)\litehtml\document.obj \
    $(OBJDIR)\litehtml\document_container.obj \
    $(OBJDIR)\litehtml\el_anchor.obj \
    $(OBJDIR)\litehtml\el_base.obj \
    $(OBJDIR)\litehtml\el_before_after.obj \
    $(OBJDIR)\litehtml\el_body.obj \
    $(OBJDIR)\litehtml\el_break.obj \
    $(OBJDIR)\litehtml\el_cdata.obj \
    $(OBJDIR)\litehtml\el_comment.obj \
    $(OBJDIR)\litehtml\el_div.obj \
    $(OBJDIR)\litehtml\element.obj \
    $(OBJDIR)\litehtml\el_font.obj \
    $(OBJDIR)\litehtml\el_image.obj \
    $(OBJDIR)\litehtml\el_link.obj \
    $(OBJDIR)\litehtml\el_para.obj \
    $(OBJDIR)\litehtml\el_script.obj \
    $(OBJDIR)\litehtml\el_space.obj \
    $(OBJDIR)\litehtml\el_style.obj \
    $(OBJDIR)\litehtml\el_table.obj \
    $(OBJDIR)\litehtml\el_td.obj \
    $(OBJDIR)\litehtml\el_text.obj \
    $(OBJDIR)\litehtml\el_title.obj \
    $(OBJDIR)\litehtml\el_tr.obj \
    $(OBJDIR)\litehtml\encodings.obj \
    $(OBJDIR)\litehtml\html.obj \
    $(OBJDIR)\litehtml\html_tag.obj \
    $(OBJDIR)\litehtml\html_microsyntaxes.obj \
    $(OBJDIR)\litehtml\iterators.obj \
    $(OBJDIR)\litehtml\media_query.obj \
    $(OBJDIR)\litehtml\style.obj \
    $(OBJDIR)\litehtml\stylesheet.obj \
    $(OBJDIR)\litehtml\table.obj \
    $(OBJDIR)\litehtml\url.obj \
    $(OBJDIR)\litehtml\url_path.obj \
    $(OBJDIR)\litehtml\utf8_strings.obj \
    $(OBJDIR)\litehtml\web_color.obj \
    $(OBJDIR)\litehtml\num_cvt.obj \
    $(OBJDIR)\litehtml\strtod.obj \
    $(OBJDIR)\litehtml\string_id.obj \
    $(OBJDIR)\litehtml\css_properties.obj \
    $(OBJDIR)\litehtml\line_box.obj \
    $(OBJDIR)\litehtml\css_borders.obj \
    $(OBJDIR)\litehtml\render_item.obj \
    $(OBJDIR)\litehtml\render_block_context.obj \
    $(OBJDIR)\litehtml\render_block.obj \
    $(OBJDIR)\litehtml\render_inline_context.obj \
    $(OBJDIR)\litehtml\render_table.obj \
    $(OBJDIR)\litehtml\render_flex.obj \
    $(OBJDIR)\litehtml\render_image.obj \
    $(OBJDIR)\litehtml\formatting_context.obj \
    $(OBJDIR)\litehtml\flex_item.obj \
    $(OBJDIR)\litehtml\flex_line.obj \
    $(OBJDIR)\litehtml\background.obj \
    $(OBJDIR)\litehtml\gradient.obj

GUMBO_OBJECTS = \
    $(OBJDIR)\gumbo\attribute.obj \
    $(OBJDIR)\gumbo\char_ref.obj \
    $(OBJDIR)\gumbo\error.obj \
    $(OBJDIR)\gumbo\parser.obj \
    $(OBJDIR)\gumbo\string_buffer.obj \
    $(OBJDIR)\gumbo\string_piece.obj \
    $(OBJDIR)\gumbo\tag.obj \
    $(OBJDIR)\gumbo\tokenizer.obj \
    $(OBJDIR)\gumbo\utf8.obj \
    $(OBJDIR)\gumbo\util.obj \
    $(OBJDIR)\gumbo\vector.obj

{$(LITEHTML)\src}.cpp{$(OBJDIR)\litehtml}.obj:
	@if not exist "$(OBJDIR)\litehtml\." mkdir "$(OBJDIR)\litehtml"
	cl /nologo /c /W4 /O2 /MT /EHsc /std:c++17 /permissive- /utf-8 /I$(LITEHTML)\include\litehtml /I$(GUMBO)\include /Fo"$@" $<

{$(GUMBO)}.c{$(OBJDIR)\gumbo}.obj:
	@if not exist "$(OBJDIR)\gumbo\." mkdir "$(OBJDIR)\gumbo"
	cl /nologo /c /TC /std:c11 /O2 /MT /wd4244 /wd4267 /I$(GUMBO)\include /I$(GUMBO)\include\gumbo /I$(GUMBO)\visualc\include /Fo"$@" $<

$(LITEHTML_OBJECTS): $(LITEHTML_HEADERS) $(GUMBO_HEADERS) litehtml.mak
$(GUMBO_OBJECTS): $(GUMBO_HEADERS) litehtml.mak

$(LITEHTML_LIB): $(LITEHTML_OBJECTS)
	lib /nologo /out:"$@" $(LITEHTML_OBJECTS)

$(GUMBO_LIB): $(GUMBO_OBJECTS)
	lib /nologo /out:"$@" $(GUMBO_OBJECTS)