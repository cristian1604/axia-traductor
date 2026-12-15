#include "wxPlotPanel.h"
#include "wxTurnView3D.h"
#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/graphics.h>
#include <wx/settings.h>
#include <cmath>
#include <algorithm>

namespace {

const double PI = 3.14159265358979323846;
const double SCALE_MIN = 0.02;     // píxeles por mm
const double SCALE_MAX = 5000;
const double ZOOM_STEP = 1.2;      // por muesca de rueda, como el simulador anterior

// "12.500" -> "12.5", "-0.000" -> "0"
wxString fmt_mm(double v, int decimals) {
	wxString s = wxString::Format(wxT("%.*f"), decimals, v);
	if (s.Find('.') != wxNOT_FOUND) {
		while (s.EndsWith(wxT("0"))) s.RemoveLast();
		if (s.EndsWith(wxT("."))) s.RemoveLast();
	}
	if (s == wxT("-0")) s = wxT("0");
	return s;
}

// Menor paso "redondo" (1, 2, 5 x 10^n) mayor o igual que min_value
double nice_step(double min_value) {
	if (min_value <= 0) return 1;
	double e = std::pow(10.0, std::floor(std::log10(min_value)));
	const double m[] = { 1, 2, 5, 10 };
	for (int k = 0; k < 4; ++k) if (m[k] * e >= min_value) return m[k] * e;
	return 10 * e;
}

wxColour with_alpha(const wxColour &c, int alpha) {
	return wxColour(c.Red(), c.Green(), c.Blue(), (unsigned char) std::max(0, std::min(255, alpha)));
}

const wxString DELTA = wxString::FromUTF8("\xCE\x94");   // Δ

} // namespace

PlotColours default_plot_colours() {
	PlotColours c;
	c.background = wxColour(18, 28, 58);      // azul marino, como el simulador anterior
	c.feed       = wxColour(255, 214, 0);
	c.rapid      = wxColour(150, 165, 190);
	c.current    = wxColour(80, 240, 255);
	c.unresolved = wxColour(255, 96, 96);
	c.grid       = wxColour(40, 54, 92);
	c.axes       = wxColour(110, 126, 162);
	c.text       = wxColour(214, 220, 232);
	c.ref        = wxColour(192, 192, 192);
	c.stock      = wxColour(150, 118, 70, 40);
	c.stock_edge = wxColour(150, 118, 70, 120);
	c.section    = wxColour(176, 140, 88, 170);
	c.section_edge = wxColour(230, 196, 140);
	c.measure    = wxColour(140, 255, 170);
	c.future_alpha = 90;
	return c;
}

wxPlotPanel::wxPlotPanel(wxWindow *parent, wxWindowID id)
	: wxPanel(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_SUNKEN | wxWANTS_CHARS | wxFULL_REPAINT_ON_RESIZE),
	  m_colours(default_plot_colours()), m_tools(default_tool_table()) {
	SetBackgroundStyle(wxBG_STYLE_PAINT);
	SetBackgroundColour(m_colours.background);
	m_font = wxSystemSettings::GetFont(wxSYS_DEFAULT_GUI_FONT);
	SetCursor(wxCursor(wxCURSOR_CROSS));

	Bind(wxEVT_PAINT, &wxPlotPanel::OnPaint, this);
	Bind(wxEVT_SIZE, &wxPlotPanel::OnSize, this);
	Bind(wxEVT_MOUSEWHEEL, &wxPlotPanel::OnWheel, this);
	Bind(wxEVT_LEFT_DOWN, &wxPlotPanel::OnMouseDown, this);
	Bind(wxEVT_MIDDLE_DOWN, &wxPlotPanel::OnMouseDown, this);
	Bind(wxEVT_LEFT_UP, &wxPlotPanel::OnMouseUp, this);
	Bind(wxEVT_MIDDLE_UP, &wxPlotPanel::OnMouseUp, this);
	Bind(wxEVT_MOTION, &wxPlotPanel::OnMouseMove, this);
	Bind(wxEVT_LEAVE_WINDOW, &wxPlotPanel::OnMouseLeave, this);
	Bind(wxEVT_LEFT_DCLICK, &wxPlotPanel::OnDoubleClick, this);
	Bind(wxEVT_MOUSE_CAPTURE_LOST, &wxPlotPanel::OnCaptureLost, this);
	Bind(wxEVT_KEY_DOWN, &wxPlotPanel::OnKey, this);
}

// ---- Estado --------------------------------------------------------------------

void wxPlotPanel::SetPath(const CncPath &path) {
	bool had = !m_path.segments.empty();
	m_path = path;
	m_stock_def = stock_from_path(m_path, m_tools);
	m_full_stock = HasStock() ? simulate_stock(m_path, m_stock_def, m_tools, -1) : TurnStock();
	m_stock_line = -2;
	RecomputeStock();
	if (!had) FitToPath();
	Refresh();
}

void wxPlotPanel::SetCurrentLine(int line) {
	if (line == m_current) return;
	m_current = line;
	RecomputeStock();
	Refresh();
}

void wxPlotPanel::SetShowStock(bool show) {
	if (show == m_show_stock) return;
	m_show_stock = show;
	SetPath(m_path);   // recalcula la simulación completa y la parcial
	if (!m_user_view) FitToPath();   // el tubo entra o sale del encuadre
}

void wxPlotPanel::SetToolTable(const ToolTable &tools) {
	m_tools = tools;
	SetPath(m_path);
}

// Sección hasta la línea actual (o completa). La completa ya está calculada.
void wxPlotPanel::RecomputeStock() {
	if (!HasStock()) {
		m_stock = TurnStock();
		m_stock_line = -2;
	} else if (m_stock_line != m_current) {
		m_stock = (m_current < 0) ? m_full_stock : simulate_stock(m_path, m_stock_def, m_tools, m_current);
		m_stock_line = m_current;
	}
	UpdateSnapPoints();
	UpdateView3D();
}

// ---- Vista 3D ------------------------------------------------------------------

bool wxPlotPanel::View3DSupported() {
	return wxTurnView3D::IsSupported();
}

void wxPlotPanel::SetView3D(bool on) {
	if (on && !m_view3d) {
		if (!View3DSupported()) return;
		m_view3d = new wxTurnView3D(this);
		m_view3d->SetColours(m_colours);
		m_view3d->SetSize(GetClientSize());
	}
	bool simulated = HasStock();
	m_mode3d = on && m_view3d;
	if (HasStock() != simulated) SetPath(m_path);   // la 3D necesita la pieza aunque el 2D no la muestre
	if (m_view3d) m_view3d->Show(m_mode3d);
	UpdateView3D();
	Refresh();
}

bool wxPlotPanel::CurrentToolPosition(CncPoint &out) const {
	const CncSegment *last = NULL;
	for (size_t k = 0; k < m_path.segments.size(); ++k) {
		const CncSegment &s = m_path.segments[k];
		if (m_current >= 0 && s.line > m_current) break;
		last = &s;
	}
	if (!last) return false;
	out = last->to;
	return true;
}

void wxPlotPanel::UpdateView3D() {
	if (!m_mode3d || !m_view3d) return;
	CncPoint tool;
	if (!CurrentToolPosition(tool)) tool = cnc_initial_position();
	m_view3d->SetScene(m_stock, m_path, m_current, tool);
}

void wxPlotPanel::ClearDimensions() {
	m_dims.clear();
	m_have_first = false;
	Refresh();
}

void wxPlotPanel::SetColours(const PlotColours &c) {
	m_colours = c;
	SetBackgroundColour(c.background);
	if (m_view3d) m_view3d->SetColours(c);
	Refresh();
}

void wxPlotPanel::SetShowFuture(bool show) {
	m_show_future = show;
	Refresh();
}

void wxPlotPanel::SetShowRapids(bool show) {
	m_show_rapids = show;
	Refresh();
}

// ---- Vista ---------------------------------------------------------------------

void wxPlotPanel::ToScreen(double z, double r, double &u, double &v) const {
	u = m_ox + z * m_scale;
	v = m_oy - r * m_scale;
}

CncPoint wxPlotPanel::ToWorld(const wxPoint &p) const {
	CncPoint w;
	w.z = (p.x - m_ox) / m_scale;
	w.r = (m_oy - p.y) / m_scale;
	return w;
}

void wxPlotPanel::FitToPath() {
	wxSize sz = GetClientSize();
	if (sz.x <= 0 || sz.y <= 0) return;
	CncBounds b = m_path.feed_bounds();
	if (m_show_stock && m_stock_def.valid()) {
		b.add(m_stock_def.z_face, m_stock_def.outer_diameter / 2);
		b.add(m_stock_def.z_end, m_stock_def.inner_diameter / 2);
	}
	if (!b.valid) {
		// Sin nada que encuadrar: origen al centro y escala moderada
		m_scale = 2;
		m_ox = sz.x / 2.0;
		m_oy = sz.y / 2.0;
	} else {
		double dz = std::max(b.zmax - b.zmin, 1.0), dr = std::max(b.rmax - b.rmin, 1.0);
		m_scale = std::min(sz.x * 0.86 / dz, sz.y * 0.86 / dr);
		m_scale = std::max(SCALE_MIN, std::min(SCALE_MAX, m_scale));
		double cz = (b.zmin + b.zmax) / 2, cr = (b.rmin + b.rmax) / 2;
		m_ox = sz.x / 2.0 - cz * m_scale;
		m_oy = sz.y / 2.0 + cr * m_scale;
	}
	m_user_view = false;
	Refresh();
}

void wxPlotPanel::ZoomAt(const wxPoint &p, double factor) {
	double ns = std::max(SCALE_MIN, std::min(SCALE_MAX, m_scale * factor));
	factor = ns / m_scale;
	// El punto del mundo bajo el cursor no se mueve
	m_ox = p.x - (p.x - m_ox) * factor;
	m_oy = p.y - (p.y - m_oy) * factor;
	m_scale = ns;
	m_user_view = true;
	UpdateSnap();
	Refresh();
}

void wxPlotPanel::ZoomCentre(double factor) {
	wxSize sz = GetClientSize();
	ZoomAt(wxPoint(sz.x / 2, sz.y / 2), factor);
}

// ---- Medición ------------------------------------------------------------------

// Vértices a los que se engancha el puntero: los del perfil de la pieza o, sin
// pieza, los extremos de los avances
void wxPlotPanel::UpdateSnapPoints() {
	m_snap_points.clear();
	if (m_show_stock && m_stock_def.valid()) {
		m_snap_points = m_stock.vertices();
	} else {
		for (size_t k = 0; k < m_path.segments.size(); ++k) {
			const CncSegment &s = m_path.segments[k];
			if (s.kind == SEG_RAPID || s.unresolved) continue;
			if (m_current >= 0 && s.line > m_current) break;
			m_snap_points.push_back(s.from);
			m_snap_points.push_back(s.to);
		}
	}
	UpdateSnap();
}

void wxPlotPanel::UpdateSnap() {
	m_snapped = false;
	if (!m_have_mouse) return;
	double best = LineWidth(10);
	best *= best;
	for (size_t k = 0; k < m_snap_points.size(); ++k) {
		double u, v;
		ToScreen(m_snap_points[k].z, m_snap_points[k].r, u, v);
		double d = (u - m_mouse.x) * (u - m_mouse.x) + (v - m_mouse.y) * (v - m_mouse.y);
		if (d < best) {
			best = d;
			m_snapped = true;
			m_snap = m_snap_points[k];
		}
	}
}

// Clic sin arrastre: primer punto o cota completa
void wxPlotPanel::ClickAt(const wxPoint &p) {
	CncPoint w = m_snapped ? m_snap : ToWorld(p);
	if (!m_have_first) {
		m_first = w;
		m_have_first = true;
	} else {
		PlotDimension d;
		d.a = m_first;
		d.b = w;
		m_dims.push_back(d);
		m_have_first = false;
	}
	Refresh();
}

// ---- Eventos -------------------------------------------------------------------

void wxPlotPanel::OnSize(wxSizeEvent &event) {
	if (!m_user_view) FitToPath();
	if (m_view3d) m_view3d->SetSize(GetClientSize());
	Refresh();
	event.Skip();
}

void wxPlotPanel::OnWheel(wxMouseEvent &event) {
	int delta = event.GetWheelDelta();
	if (delta <= 0) delta = 120;
	double notches = (double) event.GetWheelRotation() / delta;
	ZoomAt(event.GetPosition(), std::pow(ZOOM_STEP, notches));
}

void wxPlotPanel::OnMouseDown(wxMouseEvent &event) {
	SetFocus();
	m_dragging = true;
	m_moved = false;
	m_press = event.GetPosition();
	m_drag_last = m_press;
	CaptureMouse();
}

void wxPlotPanel::OnMouseUp(wxMouseEvent &event) {
	if (m_dragging) {
		m_dragging = false;
		if (HasCapture()) ReleaseMouse();
		SetCursor(wxCursor(wxCURSOR_CROSS));
		if (!m_moved && event.GetButton() == wxMOUSE_BTN_LEFT) ClickAt(event.GetPosition());
	}
	event.Skip();
}

void wxPlotPanel::OnCaptureLost(wxMouseCaptureLostEvent &event) {
	m_dragging = false;
	SetCursor(wxCursor(wxCURSOR_CROSS));
}

void wxPlotPanel::OnMouseMove(wxMouseEvent &event) {
	m_have_mouse = true;
	m_mouse = event.GetPosition();
	if (m_dragging && (event.LeftIsDown() || event.MiddleIsDown())) {
		wxPoint d = m_mouse - m_drag_last;
		if (!m_moved) {
			wxPoint total = m_mouse - m_press;
			if (std::abs(total.x) + std::abs(total.y) >= FromDIP(3)) {
				m_moved = true;
				SetCursor(wxCursor(wxCURSOR_SIZING));
			}
		}
		if (m_moved) {
			m_ox += d.x;
			m_oy += d.y;
			m_user_view = true;
		}
		m_drag_last = m_mouse;
	}
	UpdateSnap();
	Refresh();   // coordenadas del puntero y enganche
}

void wxPlotPanel::OnMouseLeave(wxMouseEvent &event) {
	m_have_mouse = false;
	m_snapped = false;
	Refresh();
	event.Skip();
}

void wxPlotPanel::OnDoubleClick(wxMouseEvent &event) {
	m_have_first = false;   // el primer clic del doble clic no empieza una cota
	FitToPath();
}

void wxPlotPanel::OnKey(wxKeyEvent &event) {
	switch (event.GetKeyCode()) {
	case WXK_HOME:
		FitToPath();
		break;
	case '+': case WXK_NUMPAD_ADD: case WXK_ADD:
		ZoomCentre(ZOOM_STEP);
		break;
	case '-': case WXK_NUMPAD_SUBTRACT: case WXK_SUBTRACT:
		ZoomCentre(1 / ZOOM_STEP);
		break;
	case WXK_ESCAPE:
		ClearDimensions();
		break;
	case WXK_BACK:
		if (m_have_first) m_have_first = false;
		else if (!m_dims.empty()) m_dims.pop_back();
		Refresh();
		break;
	default:
		event.Skip();
	}
}

// ---- Dibujo --------------------------------------------------------------------

double wxPlotPanel::LineWidth(double dip) const {
	return dip * GetDPIScaleFactor();
}

void wxPlotPanel::OnPaint(wxPaintEvent &event) {
	wxAutoBufferedPaintDC dc(this);
	dc.SetBackground(wxBrush(m_colours.background));
	dc.Clear();
	wxGraphicsContext *gc = wxGraphicsContext::Create(dc);
	if (!gc) return;
	gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
	gc->SetInterpolationQuality(wxINTERPOLATION_BEST);

	DrawStock(gc);
	DrawGrid(gc);
	DrawRefs(gc);
	DrawPath(gc);
	DrawToolMarker(gc);
	DrawMeasurements(gc);
	DrawOverlay(gc);
	delete gc;
}

// Bruto (tenue) y, sobre él, el material que queda hasta la línea actual
void wxPlotPanel::DrawStock(wxGraphicsContext *gc) {
	if (!m_show_stock || !m_stock_def.valid()) return;
	double u0, v0, u1, v1;
	ToScreen(m_stock_def.z_end, m_stock_def.outer_diameter / 2, u0, v0);
	ToScreen(m_stock_def.z_face, m_stock_def.inner_diameter / 2, u1, v1);
	gc->SetBrush(wxBrush(m_colours.stock));
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.stock_edge).Width(LineWidth(1)).Style(wxPENSTYLE_SHORT_DASH)));
	gc->DrawRectangle(u0, v0, u1 - u0, v1 - v0);

	if (m_stock.rings.empty()) return;
	wxGraphicsPath section = gc->CreatePath();
	for (size_t k = 0; k < m_stock.rings.size(); ++k) {
		const Ring &ring = m_stock.rings[k];
		if (ring.size() < 3) continue;
		double u, v;
		ToScreen(ring[0].z, ring[0].r, u, v);
		section.MoveToPoint(u, v);
		for (size_t i = 1; i < ring.size(); ++i) {
			ToScreen(ring[i].z, ring[i].r, u, v);
			section.AddLineToPoint(u, v);
		}
		section.CloseSubpath();
	}
	gc->SetBrush(wxBrush(m_colours.section));
	gc->FillPath(section, wxODDEVEN_RULE);
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.section_edge).Width(LineWidth(1.2))));
	gc->StrokePath(section);

	// Ranuras hechas con una cuchilla de ancho supuesto: se marcan
	for (size_t k = 0; k < m_stock.assumed.size(); ++k) {
		const AssumedGroove &g = m_stock.assumed[k];
		double a, b, c, d;
		ToScreen(g.z_from, g.r_to, a, b);
		ToScreen(g.z_to, g.r_from, c, d);
		gc->SetBrush(*wxTRANSPARENT_BRUSH);
		gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.unresolved).Width(LineWidth(1)).Style(wxPENSTYLE_SHORT_DASH)));
		gc->DrawRectangle(a, b, c - a, d - b);
		gc->SetFont(m_font, m_colours.unresolved);
		gc->DrawText(wxT("ancho supuesto"), a, b - LineWidth(16));
	}
}

void wxPlotPanel::DrawGrid(wxGraphicsContext *gc) {
	wxSize sz = GetClientSize();
	CncPoint tl = ToWorld(wxPoint(0, 0)), br = ToWorld(wxPoint(sz.x, sz.y));
	double zmin = tl.z, zmax = br.z, rmin = br.r, rmax = tl.r;

	// Pasos: al menos 70 píxeles entre líneas; en X el rótulo es el diámetro
	double step_z = nice_step(70 / m_scale);
	double step_x = nice_step(2 * 70 / m_scale);

	gc->SetFont(m_font, m_colours.text);
	double tw, th;
	gc->GetTextExtent(wxT("0"), &tw, &th);

	wxGraphicsPath grid = gc->CreatePath();
	wxGraphicsPath axes = gc->CreatePath();
	for (double z = std::ceil(zmin / step_z) * step_z; z <= zmax; z += step_z) {
		double u, v;
		ToScreen(z, 0, u, v);
		wxGraphicsPath &p = (std::fabs(z) < step_z * 1e-6) ? axes : grid;
		p.MoveToPoint(u, 0);
		p.AddLineToPoint(u, sz.y);
	}
	for (double x = std::ceil(2 * rmin / step_x) * step_x; x <= 2 * rmax; x += step_x) {
		double u, v;
		ToScreen(0, x / 2, u, v);
		if (std::fabs(x) < step_x * 1e-6) continue;   // el eje Z se dibuja aparte, como línea de centro
		grid.MoveToPoint(0, v);
		grid.AddLineToPoint(sz.x, v);
	}
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.grid).Width(LineWidth(1))));
	gc->StrokePath(grid);
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.axes).Width(LineWidth(1))));
	gc->StrokePath(axes);
	// Eje de la pieza (X0): trazo y punto
	{
		double u, v;
		ToScreen(0, 0, u, v);
		if (v >= 0 && v <= sz.y) {
			gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.axes).Width(LineWidth(1)).Style(wxPENSTYLE_DOT_DASH)));
			gc->StrokeLine(0, v, sz.x, v);
		}
	}

	// Rótulos: Z abajo, X (diámetro) a la izquierda
	for (double z = std::ceil(zmin / step_z) * step_z; z <= zmax; z += step_z) {
		double u, v;
		ToScreen(z, 0, u, v);
		gc->DrawText(fmt_mm(z, 3), u + 3, sz.y - th - 2);
	}
	for (double x = std::ceil(2 * rmin / step_x) * step_x; x <= 2 * rmax; x += step_x) {
		double u, v;
		ToScreen(0, x / 2, u, v);
		if (v > sz.y - th - 4) continue;   // no pisar los rótulos de Z
		gc->DrawText(fmt_mm(x, 3), 3, v - th - 1);
	}
}

void wxPlotPanel::DrawRefs(wxGraphicsContext *gc) {
	if (m_path.refs.empty()) return;
	wxSize sz = GetClientSize();
	wxGraphicsPath nominal = gc->CreatePath(), aux = gc->CreatePath();
	for (size_t k = 0; k < m_path.refs.size(); ++k) {
		const CncRefLine &r = m_path.refs[k];
		wxGraphicsPath &p = r.nominal ? nominal : aux;
		double u, v;
		if (r.vertical) {
			ToScreen(r.value, 0, u, v);
			p.MoveToPoint(u, 0);
			p.AddLineToPoint(u, sz.y);
		} else {
			ToScreen(0, r.value, u, v);
			p.MoveToPoint(0, v);
			p.AddLineToPoint(sz.x, v);
		}
	}
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.ref).Width(LineWidth(1)).Style(wxPENSTYLE_DOT_DASH)));
	gc->StrokePath(nominal);
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.ref).Width(LineWidth(1)).Style(wxPENSTYLE_SHORT_DASH)));
	gc->StrokePath(aux);
}

void wxPlotPanel::AddSegment(wxGraphicsPath &path, const CncSegment &s) const {
	double u0, v0, u1, v1;
	ToScreen(s.from.z, s.from.r, u0, v0);
	ToScreen(s.to.z, s.to.r, u1, v1);
	path.MoveToPoint(u0, v0);
	if (!s.is_arc() || s.radius <= 0) {
		path.AddLineToPoint(u1, v1);
		return;
	}
	// En pantalla el eje vertical apunta hacia abajo: el ángulo cambia de signo
	double cu, cv;
	ToScreen(s.center.z, s.center.r, cu, cv);
	double a0 = -std::atan2(s.from.r - s.center.r, s.from.z - s.center.z);
	double a1 = -std::atan2(s.to.r - s.center.r, s.to.z - s.center.z);
	path.AddArc(cu, cv, s.radius * m_scale, a0, a1, s.kind == SEG_ARC_CW);
}

void wxPlotPanel::DrawPath(wxGraphicsContext *gc) {
	if (m_path.segments.empty()) return;
	const bool tracking = (m_current >= 0);
	wxGraphicsPath feed = gc->CreatePath(), rapid = gc->CreatePath();
	wxGraphicsPath feed_future = gc->CreatePath(), rapid_future = gc->CreatePath();
	wxGraphicsPath current = gc->CreatePath(), unresolved = gc->CreatePath();
	bool has_future = false;

	for (size_t k = 0; k < m_path.segments.size(); ++k) {
		const CncSegment &s = m_path.segments[k];
		if (s.kind == SEG_RAPID && !m_show_rapids) continue;
		if (s.unresolved) { AddSegment(unresolved, s); continue; }
		if (tracking && s.line == m_current) { AddSegment(current, s); continue; }
		if (tracking && s.line > m_current) {
			if (!m_show_future) continue;
			has_future = true;
			AddSegment(s.kind == SEG_RAPID ? rapid_future : feed_future, s);
			continue;
		}
		AddSegment(s.kind == SEG_RAPID ? rapid : feed, s);
	}

	const double w = LineWidth(1.4);
	if (has_future) {
		gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(with_alpha(m_colours.rapid, m_colours.future_alpha)).Width(w).Style(wxPENSTYLE_DOT)));
		gc->StrokePath(rapid_future);
		gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(with_alpha(m_colours.feed, m_colours.future_alpha)).Width(w)));
		gc->StrokePath(feed_future);
	}
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.rapid).Width(w).Style(wxPENSTYLE_DOT)));
	gc->StrokePath(rapid);
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.feed).Width(w)));
	gc->StrokePath(feed);
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.unresolved).Width(w).Style(wxPENSTYLE_SHORT_DASH)));
	gc->StrokePath(unresolved);
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.current).Width(LineWidth(3))));
	gc->StrokePath(current);
}

void wxPlotPanel::DrawToolMarker(wxGraphicsContext *gc) {
	// Posición de la herramienta tras la línea actual (o al final del programa)
	CncPoint tool;
	if (!CurrentToolPosition(tool)) return;
	double u, v;
	ToScreen(tool.z, tool.r, u, v);
	double R = LineWidth(5), L = LineWidth(9);
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.current).Width(LineWidth(1.5))));
	gc->SetBrush(wxBrush(with_alpha(m_colours.current, 60)));
	gc->DrawEllipse(u - R, v - R, 2 * R, 2 * R);
	gc->StrokeLine(u - L, v, u + L, v);
	gc->StrokeLine(u, v - L, u, v + L);
}

// Texto con un fondo semitransparente para que se lea sobre el dibujo
void wxPlotPanel::DrawLabel(wxGraphicsContext *gc, const wxString &text, double x, double y, const wxColour &colour) {
	gc->SetFont(m_font, colour);
	double tw, th;
	gc->GetTextExtent(text, &tw, &th);
	double pad = LineWidth(3);
	gc->SetBrush(wxBrush(with_alpha(m_colours.background, 200)));
	gc->SetPen(*wxTRANSPARENT_PEN);
	gc->DrawRoundedRectangle(x - pad, y - pad, tw + 2 * pad, th + 2 * pad, LineWidth(2));
	gc->DrawText(text, x, y);
}

void wxPlotPanel::DrawMeasurements(wxGraphicsContext *gc) {
	const wxColour &c = m_colours.measure;
	const double m = LineWidth(4);

	// Cotas ya fijadas
	for (size_t k = 0; k < m_dims.size(); ++k) {
		const PlotDimension &d = m_dims[k];
		double ua, va, ub, vb;
		ToScreen(d.a.z, d.a.r, ua, va);
		ToScreen(d.b.z, d.b.r, ub, vb);
		gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(c).Width(LineWidth(1.5))));
		gc->StrokeLine(ua, va, ub, vb);
		gc->SetBrush(wxBrush(c));
		gc->DrawRectangle(ua - m / 2, va - m / 2, m, m);
		gc->DrawRectangle(ub - m / 2, vb - m / 2, m, m);
		double dr = std::fabs(d.b.r - d.a.r), dz = std::fabs(d.b.z - d.a.z);
		wxString text = DELTA + wxT("X ") + fmt_mm(2 * dr, 3) + wxT(" (r ") + fmt_mm(dr, 3) + wxT(")   ")
		              + DELTA + wxT("Z ") + fmt_mm(dz, 3) + wxT("   d ") + fmt_mm(std::sqrt(dr * dr + dz * dz), 3);
		DrawLabel(gc, text, (ua + ub) / 2 + LineWidth(6), (va + vb) / 2 - LineWidth(18), c);
	}

	// Primer punto de una cota en curso: línea elástica hasta el puntero (o el enganche)
	if (m_have_first) {
		double ua, va;
		ToScreen(m_first.z, m_first.r, ua, va);
		gc->SetBrush(wxBrush(c));
		gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(c).Width(LineWidth(1))));
		gc->DrawRectangle(ua - m / 2, va - m / 2, m, m);
		if (m_have_mouse) {
			CncPoint w = m_snapped ? m_snap : ToWorld(m_mouse);
			double ub, vb;
			ToScreen(w.z, w.r, ub, vb);
			gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(c).Width(LineWidth(1)).Style(wxPENSTYLE_SHORT_DASH)));
			gc->StrokeLine(ua, va, ub, vb);
			double dr = std::fabs(w.r - m_first.r), dz = std::fabs(w.z - m_first.z);
			wxString text = DELTA + wxT("X ") + fmt_mm(2 * dr, 3) + wxT("   ") + DELTA + wxT("Z ") + fmt_mm(dz, 3);
			DrawLabel(gc, text, (ua + ub) / 2 + LineWidth(6), (va + vb) / 2 - LineWidth(18), c);
		}
	}

	// Enganche: marca y coordenadas del vértice
	if (m_snapped) {
		double u, v;
		ToScreen(m_snap.z, m_snap.r, u, v);
		double s = LineWidth(5);
		gc->SetBrush(*wxTRANSPARENT_BRUSH);
		gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(c).Width(LineWidth(1.5))));
		gc->DrawRectangle(u - s, v - s, 2 * s, 2 * s);
		DrawLabel(gc, wxT("X ") + fmt_mm(m_snap.x(), 3) + wxT("  Z ") + fmt_mm(m_snap.z, 3), u + LineWidth(10), v + LineWidth(6), c);
	}
}

void wxPlotPanel::DrawOverlay(wxGraphicsContext *gc) {
	wxSize sz = GetClientSize();
	gc->SetFont(m_font, m_colours.text);
	wxString text;
	if (m_have_mouse) {
		CncPoint w = m_snapped ? m_snap : ToWorld(m_mouse);
		text = wxString::Format(wxT("X %s   Z %s"), fmt_mm(w.x(), 3), fmt_mm(w.z, 3));
	} else if (m_path.segments.empty()) {
		text = wxT("Sin trayectoria");
	} else {
		return;
	}
	double tw, th;
	gc->GetTextExtent(text, &tw, &th);
	double pad = LineWidth(6);
	double x = sz.x - tw - 2 * pad - LineWidth(4), y = LineWidth(4);
	gc->SetBrush(wxBrush(with_alpha(m_colours.background, 200)));
	gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_colours.grid).Width(LineWidth(1))));
	gc->DrawRoundedRectangle(x, y, tw + 2 * pad, th + 2 * pad, LineWidth(3));
	gc->DrawText(text, x + pad, y + pad);
}
