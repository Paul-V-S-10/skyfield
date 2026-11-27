// Skyfield RC - minimal XML parser for CRRCSim model files.
#include "CrrcXml.h"

#include <cctype>
#include <cstdlib>
#include <string>

namespace crrc
{
std::vector<std::string>& XmlErrors()
{
	static std::vector<std::string> Errors;
	return Errors;
}

namespace
{
std::vector<std::string> SplitPath(const std::string& Path)
{
	std::vector<std::string> Out;
	size_t Start = 0;
	while (Start <= Path.size())
	{
		const size_t Dot = Path.find('.', Start);
		if (Dot == std::string::npos)
		{
			Out.push_back(Path.substr(Start));
			break;
		}
		Out.push_back(Path.substr(Start, Dot - Start));
		Start = Dot + 1;
	}
	return Out;
}

std::string DecodeEntities(const std::string& In)
{
	std::string Out;
	Out.reserve(In.size());
	for (size_t i = 0; i < In.size(); ++i)
	{
		if (In[i] != '&')
		{
			Out += In[i];
			continue;
		}
		const size_t Semi = In.find(';', i);
		if (Semi == std::string::npos || Semi - i > 10)
		{
			Out += '&'; // CRRCSim tolerates bare '&'
			continue;
		}
		const std::string Ent = In.substr(i + 1, Semi - i - 1);
		if (Ent == "amp") Out += '&';
		else if (Ent == "lt") Out += '<';
		else if (Ent == "gt") Out += '>';
		else if (Ent == "quot") Out += '"';
		else if (Ent == "apos") Out += '\'';
		else if (!Ent.empty() && Ent[0] == '#')
		{
			const long Code = (Ent.size() > 1 && (Ent[1] == 'x' || Ent[1] == 'X')) ? std::strtol(Ent.c_str() + 2, nullptr, 16) : std::strtol(Ent.c_str() + 1, nullptr, 10);
			Out += (Code > 0 && Code < 128) ? static_cast<char>(Code) : '?';
		}
		else
		{
			Out += '&';
			continue;
		}
		i = Semi;
	}
	return Out;
}

class Parser
{
public:
	explicit Parser(const std::string& InText) : S(InText) {}

	std::unique_ptr<XNode> ParseDocument(std::string* Error)
	{
		SkipMisc();
		std::unique_ptr<XNode> Root = ParseElement();
		if (!Root && Error) *Error = Err.empty() ? "no root element" : Err;
		return Root;
	}

private:
	const std::string& S;
	size_t P = 0;
	std::string Err;

	bool StartsWith(const char* Lit) const { return S.compare(P, std::char_traits<char>::length(Lit), Lit) == 0; }
	void SkipWs() { while (P < S.size() && (S[P] == ' ' || S[P] == '\t' || S[P] == '\r' || S[P] == '\n')) ++P; }

	/** Skips whitespace, <?...?>, <!--...-->, <!DOCTYPE...>. */
	void SkipMisc()
	{
		for (;;)
		{
			SkipWs();
			if (StartsWith("<?"))
			{
				const size_t E = S.find("?>", P);
				P = E == std::string::npos ? S.size() : E + 2;
			}
			else if (StartsWith("<!--"))
			{
				const size_t E = S.find("-->", P);
				P = E == std::string::npos ? S.size() : E + 3;
			}
			else if (StartsWith("<!"))
			{
				const size_t E = S.find('>', P);
				P = E == std::string::npos ? S.size() : E + 1;
			}
			else
				return;
		}
	}

	std::string ParseName()
	{
		const size_t Start = P;
		while (P < S.size() && (std::isalnum(static_cast<unsigned char>(S[P])) || S[P] == '_' || S[P] == '-' || S[P] == ':' || S[P] == '.'))
			++P;
		return S.substr(Start, P - Start);
	}

	std::unique_ptr<XNode> ParseElement()
	{
		if (P >= S.size() || S[P] != '<')
		{
			Err = "expected '<'";
			return nullptr;
		}
		++P;
		std::unique_ptr<XNode> Node(new XNode());
		Node->Name = ParseName();
		if (Node->Name.empty())
		{
			Err = "empty element name";
			return nullptr;
		}
		// attributes
		for (;;)
		{
			SkipWs();
			if (P >= S.size())
			{
				Err = "unexpected end in tag " + Node->Name;
				return nullptr;
			}
			if (S[P] == '/' && P + 1 < S.size() && S[P + 1] == '>')
			{
				P += 2;
				return Node;
			}
			if (S[P] == '>')
			{
				++P;
				break;
			}
			const std::string AttrName = ParseName();
			SkipWs();
			if (AttrName.empty() || P >= S.size() || S[P] != '=')
			{
				Err = "bad attribute in " + Node->Name;
				return nullptr;
			}
			++P;
			SkipWs();
			const char Quote = P < S.size() ? S[P] : '\0';
			if (Quote != '"' && Quote != '\'')
			{
				Err = "unquoted attribute in " + Node->Name;
				return nullptr;
			}
			const size_t End = S.find(Quote, P + 1);
			if (End == std::string::npos)
			{
				Err = "unterminated attribute in " + Node->Name;
				return nullptr;
			}
			Node->Attrs.emplace_back(AttrName, DecodeEntities(S.substr(P + 1, End - P - 1)));
			P = End + 1;
		}
		// content
		for (;;)
		{
			if (P >= S.size())
			{
				Err = "unterminated element " + Node->Name;
				return nullptr;
			}
			if (StartsWith("</"))
			{
				P += 2;
				ParseName();
				const size_t E = S.find('>', P);
				P = E == std::string::npos ? S.size() : E + 1;
				return Node;
			}
			if (StartsWith("<!--"))
			{
				const size_t E = S.find("-->", P);
				P = E == std::string::npos ? S.size() : E + 3;
				continue;
			}
			if (StartsWith("<![CDATA["))
			{
				const size_t E = S.find("]]>", P);
				const size_t Stop = E == std::string::npos ? S.size() : E;
				Node->Text += S.substr(P + 9, Stop - P - 9);
				P = E == std::string::npos ? S.size() : E + 3;
				continue;
			}
			if (S[P] == '<')
			{
				std::unique_ptr<XNode> Child = ParseElement();
				if (!Child) return nullptr;
				Node->Children.push_back(std::move(Child));
				continue;
			}
			const size_t Next = S.find('<', P);
			const size_t Stop = Next == std::string::npos ? S.size() : Next;
			Node->Text += DecodeEntities(S.substr(P, Stop - P));
			P = Stop;
		}
	}
};
} // namespace

std::unique_ptr<XNode> ParseXml(const std::string& Text, std::string* Error)
{
	Parser Prs(Text);
	return Prs.ParseDocument(Error);
}

const XNode* XNode::FindChild(const std::string& Path) const
{
	const XNode* Cur = this;
	for (const std::string& Part : SplitPath(Path))
	{
		const XNode* Next = nullptr;
		for (const std::unique_ptr<XNode>& C : Cur->Children)
		{
			if (C->Name == Part)
			{
				Next = C.get();
				break;
			}
		}
		if (!Next) return nullptr;
		Cur = Next;
	}
	return Cur;
}

bool XNode::HasAttr(const std::string& AttrName) const { return Attr(AttrName) != nullptr; }

const std::string* XNode::Attr(const std::string& AttrName) const
{
	for (const auto& A : Attrs)
		if (A.first == AttrName) return &A.second;
	return nullptr;
}

const std::string* XNode::Resolve(const std::string& Path) const
{
	const size_t Dot = Path.rfind('.');
	const XNode* Node = Dot == std::string::npos ? this : FindChild(Path.substr(0, Dot));
	if (!Node) return nullptr;
	return Node->Attr(Dot == std::string::npos ? Path : Path.substr(Dot + 1));
}

std::string XNode::GetString(const std::string& Path) const
{
	const std::string* V = Resolve(Path);
	if (!V)
	{
		XmlErrors().push_back("missing attribute '" + Path + "' in <" + Name + ">");
		return std::string();
	}
	return *V;
}

std::string XNode::GetString(const std::string& Path, const std::string& Def) const
{
	const std::string* V = Resolve(Path);
	return V ? *V : Def;
}

double XNode::GetDouble(const std::string& Path) const
{
	const std::string* V = Resolve(Path);
	if (!V)
	{
		XmlErrors().push_back("missing attribute '" + Path + "' in <" + Name + ">");
		return 0.0;
	}
	return std::strtod(V->c_str(), nullptr);
}

double XNode::GetDouble(const std::string& Path, double Def) const
{
	const std::string* V = Resolve(Path);
	if (!V) return Def;
	char* End = nullptr;
	const double D = std::strtod(V->c_str(), &End);
	return End == V->c_str() ? Def : D;
}

std::vector<const XNode*> XNode::ChildrenNamed(const std::string& Tag) const
{
	std::vector<const XNode*> Out;
	for (const std::unique_ptr<XNode>& C : Children)
		if (C->Name == Tag) Out.push_back(C.get());
	return Out;
}
} // namespace crrc
