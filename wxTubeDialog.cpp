#include "wxTubeDialog.h"
#include <wx/button.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

// Acepta coma o punto decimal, sin depender de la configuración regional
static bool parse_diameter(const wxTextCtrl *ctrl, double &out) {
	wxString s = ctrl->GetValue();
	s.Trim(true).Trim(false);
	s.Replace(wxT(","), wxT("."));
	return s.ToCDouble(&out);
}

static wxString format_diameter(double v) {
	wxString s = wxString::FromCDouble(v, 3);
	while (s.EndsWith(wxT("0"))) s.RemoveLast();
	if (s.EndsWith(wxT("."))) s.RemoveLast();
	return s;
}

wxTubeDialog::wxTubeDialog(wxWindow *parent, const StockDefinition &current, bool manual)
	: wxDialog(parent, wxID_ANY, wxT("Medidas del tubo"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE) {

	wxBoxSizer *root = new wxBoxSizer(wxVERTICAL);

	wxString origin;
	if (!current.valid()) origin = wxT("El programa no tiene datos para estimar el tubo.");
	else if (manual) origin = wxT("Medidas cargadas a mano para este programa.");
	else if (current.deduced) origin = wxT("Medidas estimadas: el programa no trae las del tubo.");
	else origin = wxT("Medidas tomadas del encabezado del programa.");
	root->Add(new wxStaticText(this, wxID_ANY, origin), 0, wxLEFT | wxRIGHT | wxTOP, 12);

	wxFlexGridSizer *grid = new wxFlexGridSizer(2, 8, 8);
	grid->AddGrowableCol(1, 1);
	grid->Add(new wxStaticText(this, wxID_ANY, wxT("Diámetro exterior (mm):")), 0, wxALIGN_CENTER_VERTICAL);
	m_outer = new wxTextCtrl(this, wxID_ANY, current.valid() ? format_diameter(current.outer_diameter) : wxString(),
	                         wxDefaultPosition, FromDIP(wxSize(110, -1)));
	grid->Add(m_outer, 1, wxEXPAND);
	grid->Add(new wxStaticText(this, wxID_ANY, wxT("Diámetro interior (mm):")), 0, wxALIGN_CENTER_VERTICAL);
	m_inner = new wxTextCtrl(this, wxID_ANY, current.valid() ? format_diameter(current.inner_diameter) : wxString());
	grid->Add(m_inner, 1, wxEXPAND);
	root->Add(grid, 0, wxEXPAND | wxALL, 12);

	root->Add(new wxStaticText(this, wxID_ANY, wxT("Interior 0 si es barra maciza. Solo cambia el dibujo, no el programa.")),
	          0, wxLEFT | wxRIGHT, 12);

	wxBoxSizer *buttons = new wxBoxSizer(wxHORIZONTAL);
	wxButton *automatic = new wxButton(this, wxID_ANY, wxT("Usar las del programa"));
	automatic->Enable(manual);
	buttons->Add(automatic, 0, wxRIGHT, 24);
	buttons->AddStretchSpacer();
	wxButton *accept = new wxButton(this, wxID_OK, wxT("Aceptar"));
	accept->SetDefault();
	buttons->Add(accept, 0, wxRIGHT, 8);
	buttons->Add(new wxButton(this, wxID_CANCEL, wxT("Cancelar")));
	root->Add(buttons, 0, wxEXPAND | wxALL, 12);

	SetSizerAndFit(root);
	CentreOnParent();

	accept->Bind(wxEVT_BUTTON, &wxTubeDialog::OnAccept, this);
	automatic->Bind(wxEVT_BUTTON, &wxTubeDialog::OnAutomatic, this);
	m_outer->SetFocus();
	m_outer->SelectAll();
}

void wxTubeDialog::OnAccept(wxCommandEvent &event) {
	double outer = 0, inner = 0;
	if (!parse_diameter(m_outer, outer) || !parse_diameter(m_inner, inner) || inner < 0 || outer <= inner) {
		wxMessageBox(wxT("Revisar las medidas: el exterior tiene que ser mayor que el interior,\ny el interior 0 o más."),
		             wxT("Medidas del tubo"), wxICON_WARNING, this);
		return;
	}
	result.outer_diameter = outer;
	result.inner_diameter = inner;
	EndModal(wxID_OK);
}

void wxTubeDialog::OnAutomatic(wxCommandEvent &event) {
	result = CncStock();
	EndModal(wxID_OK);
}
